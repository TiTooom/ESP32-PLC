// The project being edited, what is selected in it, and the way back. No drawing here.
//
// A change that would give a project the page could not hold is dropped, and `refused`
// says why. Anything else is kept, finished or not: errors() lists what is left.
import type { BlockType } from "../compiler/catalog.ts";
import { describeBox } from "../compiler/boxes.ts";
import {
  declaresLocal,
  isBoxName,
  renameInCode,
} from "../compiler/box_language.ts";
import { compile } from "../compiler/compile.ts";
import type { BoardPoints, CompileResult } from "../compiler/compile.ts";
import { flatten } from "../compiler/grafcet.ts";
import { nodeIn, putTool, removeFrom, replaceIn } from "../grafcet/edit.ts";
import type { ChartNode, ChartPath, ChartTool, Target } from "../grafcet/edit.ts";
import { renameInCondition, stepOf } from "../model/condition.ts";
import {
  isName,
  kLoopLimit,
  networksOf,
  parseAddress,
} from "../model/project.ts";
import type {
  Block,
  BoxPin,
  CallAction,
  CodeBox,
  Coil,
  Element,
  GrafcetProgram,
  LadderProgram,
  Network,
  Operand,
  Part,
  Program,
  Project,
  Variable,
  VariableType,
} from "../model/project.ts";
import { checkShape, isLoopLimit } from "../model/project_check.ts";
import type { ErrorCode, ProjectError } from "../model/project_check.ts";
import { emptyChart, emptyNetwork, emptyProgram } from "./draft.ts";
import { addOutput, extend, insert, nodeAt, remove, replace } from "./edit.ts";
import type { Edit, Node, Path, Selection, Side } from "./edit.ts";
import type { Zone } from "./zones.ts";

const kHistory = 100; // changes that can be taken back

export interface Spot extends Selection {
  network: number; // of the program shown
}

export type NewElement = "contact" | "compare" | "block";

// What can be put on a drawing.
export type Tool =
  | "contact"
  | "contactOff"
  | "compare"
  | "block"
  | "coil"
  | "coilOff"
  | "set"
  | "reset";

const kCoils = {
  coil: { kind: "coil" },
  coilOff: { kind: "coil", negated: true },
  set: { kind: "set" },
  reset: { kind: "reset" },
} as const;

export const isOutputTool = (tool: Tool): tool is keyof typeof kCoils =>
  Object.hasOwn(kCoils, tool);

export interface Context {
  board: BoardPoints;
  blocks: BlockType[];
}

interface State {
  project: Project;
  program: number;
  selection: Spot | null; // in a ladder program
  part: ChartPath | null; // selected in a chart
}

export class Editor {
  readonly context: Context;
  refused: ErrorCode | null = null;
  // The steps the latest removal took besides what was selected.
  removed: number[] = [];
  private state: State;
  private past: State[] = [];
  private future: State[] = [];
  private readonly saved: (project: Project) => void;
  private readonly listeners: (() => void)[] = [];
  private compiled: { project: Project; result: CompileResult } | null = null;

  // saved: told of every new project, to keep it.
  constructor(project: Project, context: Context, saved: (project: Project) => void) {
    this.state = { project, program: 0, selection: null, part: null };
    this.context = context;
    this.saved = saved;
  }

  get project(): Project {
    return this.state.project;
  }

  get program(): number {
    return this.state.program;
  }

  get selection(): Spot | null {
    return this.state.selection;
  }

  get part(): ChartPath | null {
    return this.state.part;
  }

  get canUndo(): boolean {
    return this.past.length > 0;
  }

  get canRedo(): boolean {
    return this.future.length > 0;
  }

  // What keeps the project from running on the board.
  errors(): ProjectError[] {
    return this.compile().errors;
  }

  // The program that the board would run, or null with any error.
  binary(): Uint8Array | null {
    return this.compile().binary;
  }

  // Where each variable lives on the board, by its name.
  places(): CompileResult["places"] {
    return this.compile().places;
  }

  // Replaces the whole project, as read from the board. It can be taken back.
  load(project: Project): void {
    this.commit({ project, program: 0, selection: null, part: null });
  }

  private compile(): CompileResult {
    if (this.compiled?.project !== this.project) {
      const result = compile(this.project, this.context);
      this.compiled = { project: this.project, result };
    }
    return this.compiled.result;
  }

  listen(listener: () => void): void {
    this.listeners.push(listener);
  }

  // The selected element or coil.
  node(): Node | undefined {
    const { selection } = this;
    const network = selection === null ? undefined : this.networks()[selection.network];
    return network === undefined ? undefined : nodeAt(network, selection!.path);
  }

  // range: from the selected item to this one, in a same series.
  select(network: number, path: Path, range = false): void {
    const held = this.networks()[network];
    let selection: Spot | null = null;
    if (held !== undefined && nodeAt(held, path) !== undefined) {
      const former = this.selection?.network === network ? this.selection : null;
      selection = { network, ...(range ? extend(held, former, path) : { path }) };
    }
    this.look({ selection, part: null });
  }

  deselect(): void {
    this.look({ selection: null, part: null });
  }

  // The chart shown; empty for a ladder program.
  chart(): Part[] {
    const program = this.project.programs[this.program]!;
    return program.language === "grafcet" ? program.chart : [];
  }

  // The selected part or action of the chart shown.
  partNode(): ChartNode | undefined {
    return this.part === null ? undefined : nodeIn(this.chart(), this.part);
  }

  pickPart(path: ChartPath): void {
    const held = nodeIn(this.chart(), path) !== undefined;
    this.look({ selection: null, part: held ? path : null });
  }

  // Puts a tool on a place of the chart shown. True if what is then selected waits to be
  // typed.
  placeChart(tool: ChartTool, target: Target): boolean {
    const free = this.freeSteps();
    const edit = putTool(this.chart(), tool, target, () => free.next().value);
    if (edit === null) return false;
    const before = this.project;
    this.commit({ project: this.withChart(edit.chart), part: edit.selection });
    if (this.project === before) return false;
    const kind = this.partNode()?.kind;
    return kind !== "step" && kind !== undefined;
  }

  // Replaces the selected part or action by its new form.
  changePart(node: ChartNode): void {
    const former = this.partNode();
    if (former === undefined) return;
    let project = this.withChart(replaceIn(this.chart(), this.part!, node));
    const named = former.kind === "call" ? former.name : undefined;
    if (node.kind === "call" && node.name !== named) {
      if (this.taken(node.name, named)) return this.refuse("duplicateName");
      // What read the former instance reads the new name.
      if (named !== undefined && isName(node.name)) {
        project = renameOperands(project, named, node.name, true);
      }
    }
    if (node.kind === "step" && former.kind === "step" && node.number !== former.number) {
      const numbers = stepNumbers(this.project);
      if (numbers.includes(node.number)) return this.refuse("duplicateStep");
      if (this.taken(`X${node.number}`)) return this.refuse("duplicateName");
      // What named the step follows it, unless another one had the same number.
      const alone = numbers.filter((number) => number === former.number).length === 1;
      if (alone && Number.isInteger(node.number)) {
        project = renumber(project, former.number, node.number);
      }
    }
    this.commit({ project });
  }

  // The first step numbers that nothing uses.
  private *freeSteps(): Generator<number, number> {
    const used = new Set(stepNumbers(this.project));
    for (let number = 0; ; number++) {
      if (!used.has(number) && !this.taken(`X${number}`)) yield number;
    }
  }

  private withChart(chart: Part[]): Project {
    const programs = this.project.programs.map((program, i) =>
      i === this.program ? ({ ...program, chart } as GrafcetProgram) : program,
    );
    return { ...this.project, programs };
  }

  // blockType: of a new block; negated: of a new contact.
  add(kind: NewElement, side: Side, blockType = "", negated = false): void {
    const element: Element =
      kind === "contact"
        ? { kind, operand: "", ...(negated ? { negated } : {}) }
        : kind === "compare"
          ? { kind, op: "=", left: "", right: 0 }
          : { kind, type: blockType, name: this.freeName(blockType), pins: {} };
    this.edit((network, selection) => insert(network, selection!, element, side), true);
  }

  addOutput(coil: Coil = { kind: "coil", target: "" }): void {
    this.edit((network, selection) => addOutput(network, selection, coil), true);
  }

  // Puts a tool on a place of a drawing. from: where a drag began, for a branch around
  // several elements. True if what is then selected waits for its names.
  place(
    tool: Tool,
    network: number,
    zone: Pick<Zone, "path" | "place">,
    blockType = "",
    from?: Path,
  ): boolean {
    if (from !== undefined && zone.place === "parallel") {
      this.select(network, from);
      this.select(network, zone.path, true);
      // Two places that do not belong to one line make no branch.
      if (this.selection?.to === undefined) {
        this.deselect();
        return false;
      }
    } else {
      this.select(network, zone.path);
    }
    if (this.selection === null) return false;
    const before = this.project;
    if (isOutputTool(tool)) {
      if (zone.place === "newOutput") {
        this.addOutput({ ...kCoils[tool], target: "" });
      } else {
        const coil = this.node() as Coil;
        const { negated: _former, ...bare } = coil;
        const wanted: Coil = { ...bare, ...kCoils[tool] };
        const same = wanted.kind === coil.kind && wanted.negated === coil.negated;
        // The same coil again is only to be named.
        if (same) return true;
        this.change(wanted);
      }
    } else {
      const side =
        zone.place === "before" || zone.place === "parallel" ? zone.place : "after";
      const kind = tool === "contactOff" ? "contact" : tool;
      this.add(kind, side, blockType, tool === "contactOff");
    }
    return this.project !== before;
  }

  remove(): void {
    if (this.part === null) {
      this.edit((network, selection) => remove(network, selection!), true);
      return;
    }
    const edit = removeFrom(this.chart(), this.part);
    if (edit === null) return this.refuse("cannotRemove");
    const selected = this.partNode()!;
    const kept = new Set(flatten(edit.chart).steps.map(({ step }) => step.number));
    const gone = flatten(this.chart())
      .steps.map(({ step }) => step.number)
      .filter((number) => !kept.has(number))
      .filter((number) => selected.kind !== "step" || selected.number !== number);
    const before = this.project;
    this.commit({ project: this.withChart(edit.chart), part: edit.selection });
    if (this.project === before) return;
    this.removed = gone;
    this.tell();
  }

  // Replaces the selected element or coil by its new form.
  change(node: Node): void {
    const former = this.node();
    if (former === undefined) return;
    let renamed: [string, string] | null = null;
    if (node.kind === "block" && former.kind === "block" && node.name !== former.name) {
      if (this.taken(node.name, former.name)) return this.refuse("duplicateName");
      renamed = [former.name, node.name];
    }
    const { selection } = this;
    const edit = replace(this.networks()[selection!.network]!, selection!.path, node);
    const project = this.withNetwork(selection!.network, edit.network);
    const next =
      renamed === null ? project : renameOperands(project, renamed[0], renamed[1], true);
    this.commit({
      project: next,
      selection:
        edit.selection === null ? null : { network: selection!.network, ...edit.selection },
    });
  }

  addNetwork(): void {
    const networks = [...this.networks()];
    const at = this.selection === null ? networks.length : this.selection.network + 1;
    networks.splice(at, 0, emptyNetwork());
    this.commit({
      project: this.withProgram({ networks }),
      selection: { network: at, path: ["logic"] },
    });
  }

  removeNetwork(index: number): void {
    if (this.networks()[index] === undefined) return;
    const networks = this.networks().filter((_, i) => i !== index);
    this.commit({ project: this.withProgram({ networks }), selection: null });
  }

  // delta: -1 up, 1 down.
  moveNetwork(index: number, delta: -1 | 1): void {
    const networks = [...this.networks()];
    const other = index + delta;
    const moved = networks[index];
    const passed = networks[other];
    if (moved === undefined || passed === undefined) return;
    networks[other] = moved;
    networks[index] = passed;
    let { selection } = this;
    if (selection?.network === index) selection = { ...selection, network: other };
    else if (selection?.network === other) selection = { ...selection, network: index };
    this.commit({ project: this.withProgram({ networks }), selection });
  }

  commentNetwork(index: number, comment: string): void {
    const network = this.networks()[index];
    if (network === undefined || (network.comment ?? "") === comment) return;
    const { comment: _former, ...bare } = network;
    const next = comment === "" ? bare : { comment, ...bare };
    this.commit({ project: this.withNetwork(index, next) });
  }

  // The blocks that may be put on a drawing: those of the board, then the code boxes.
  blockTypes(): BlockType[] {
    return [...this.context.blocks, ...(this.project.boxes ?? []).map(describeBox)];
  }

  addBox(): void {
    const boxes = this.project.boxes ?? [];
    const names = new Set(boxes.map((box) => box.name.toLowerCase()));
    let number = boxes.length + 1;
    while (names.has(`box${number}`)) number++;
    const added: CodeBox = { name: `Box${number}`, kind: "function", pins: [], code: "" };
    this.commit({ project: { ...this.project, boxes: [...boxes, added] } });
  }

  removeBox(index: number): void {
    const boxes = this.project.boxes ?? [];
    if (boxes[index] === undefined) return;
    this.commit({
      project: { ...this.project, boxes: boxes.filter((_, i) => i !== index) },
    });
  }

  // A new name follows into the calls of the box.
  changeBox(index: number, patch: Partial<Omit<CodeBox, "pins">>): void {
    const former = this.project.boxes?.[index];
    if (former === undefined) return;
    const next: CodeBox = { ...former, ...patch };
    if (next.loopLimit !== undefined && !isLoopLimit(next.loopLimit)) {
      return this.refuse("badLimit");
    }
    // The usual limit is left out of the project.
    if (next.loopLimit === kLoopLimit) delete next.loopLimit;
    if (next.kind === "function" && next.pins.some((pin) => pin.direction === "memory")) {
      return this.refuse("hasMemory");
    }
    let project = this.withBox(index, next);
    if (next.name !== former.name) {
      if (!isName(next.name)) return this.refuse("badName");
      const wanted = next.name.toLowerCase();
      const other = this.blockTypes().some(
        (block) =>
          block.type.toLowerCase() === wanted &&
          block.type.toLowerCase() !== former.name.toLowerCase(),
      );
      if (other) return this.refuse("duplicateName");
      if (!this.sharedName(index)) {
        project = retyped(project, former.name, next.name);
      }
    }
    this.commit({ project });
  }

  addPin(index: number): void {
    const box = this.project.boxes?.[index];
    if (box === undefined) return;
    const names = new Set(box.pins.map((pin) => pin.name.toLowerCase()));
    let number = 1;
    while (names.has(`pin${number}`)) number++;
    const added: BoxPin = { name: `pin${number}`, type: "BOOL", direction: "in" };
    this.commit({ project: this.withBox(index, { ...box, pins: [...box.pins, added] }) });
  }

  removePin(index: number, pin: number): void {
    const box = this.project.boxes?.[index];
    if (box?.pins[pin] === undefined) return;
    const pins = box.pins.filter((_, i) => i !== pin);
    this.commit({ project: this.withBox(index, { ...box, pins }) });
  }

  // A new name follows into the code of the box, its calls and what reads its instances.
  changePin(index: number, pin: number, patch: Partial<BoxPin>): void {
    const box = this.project.boxes?.[index];
    const former = box?.pins[pin];
    if (box === undefined || former === undefined) return;
    const next: BoxPin = { ...former, ...patch };
    const kept = next.direction === "memory";
    if (!kept || (next.type !== former.type && !fits(next.initial, next.type))) {
      delete next.initial;
    }
    if (patch.initial === undefined && "initial" in patch) delete next.initial;
    let code = box.code;
    const renamed = next.name !== former.name;
    if (renamed) {
      const wanted = next.name.toLowerCase();
      if (!isName(next.name) || !isBoxName(next.name)) return this.refuse("badName");
      if (box.pins.some((held, i) => i !== pin && held.name.toLowerCase() === wanted)) {
        return this.refuse("duplicateName");
      }
      // The pin would become one with the local value.
      if (wanted !== former.name.toLowerCase() && declaresLocal(code, next.name)) {
        return this.refuse("duplicateName");
      }
      code = renameInCode(code, former.name, next.name);
    }
    const pins = box.pins.map((held, i) => (i === pin ? next : held));
    let project = this.withBox(index, { ...box, pins, code });
    if (renamed && !this.sharedName(index)) {
      project = repinned(project, box.name, former.name, next.name);
    }
    this.commit({ project });
  }

  // True if another box has the name of this one: whose calls are whose is not known, and
  // they are left alone.
  private sharedName(index: number): boolean {
    const boxes = this.project.boxes!;
    const wanted = boxes[index]!.name.toLowerCase();
    return boxes.some((box, i) => i !== index && box.name.toLowerCase() === wanted);
  }

  private withBox(index: number, box: CodeBox): Project {
    const boxes = this.project.boxes!.map((held, i) => (i === index ? box : held));
    return { ...this.project, boxes };
  }

  selectProgram(index: number): void {
    if (this.project.programs[index] === undefined || index === this.program) return;
    this.look({ program: index, selection: null, part: null });
  }

  addProgram(language: Program["language"] = "ladder"): void {
    const names = new Set(this.project.programs.map((p) => p.name.toLowerCase()));
    let number = this.project.programs.length + 1;
    while (names.has(`program${number}`)) number++;
    const name = `Program${number}`;
    const added =
      language === "ladder"
        ? emptyProgram(name)
        : emptyChart(name, this.freeSteps().next().value);
    const programs = [...this.project.programs, added];
    this.commit({
      project: { ...this.project, programs },
      program: programs.length - 1,
      selection: null,
      part: null,
    });
  }

  // The program shown; never the last one.
  removeProgram(): void {
    if (this.project.programs.length < 2) return;
    const programs = this.project.programs.filter((_, i) => i !== this.program);
    this.commit({
      project: { ...this.project, programs },
      program: Math.min(this.program, programs.length - 1),
      selection: null,
      part: null,
    });
  }

  // The program shown changes places with its neighbour: programs run in their order.
  // delta: -1 earlier, 1 later.
  moveProgram(delta: -1 | 1): void {
    const programs = [...this.project.programs];
    const other = this.program + delta;
    const moved = programs[this.program]!;
    const passed = programs[other];
    if (passed === undefined) return;
    programs[other] = moved;
    programs[this.program] = passed;
    this.commit({ project: { ...this.project, programs }, program: other });
  }

  renameProgram(name: string): void {
    const lower = name.toLowerCase();
    const other = this.project.programs.some(
      (program, i) => i !== this.program && program.name.toLowerCase() === lower,
    );
    if (other) return this.refuse("duplicateName");
    this.commit({ project: this.withProgram({ name }) });
  }

  // A new boolean variable with a free name.
  addVariable(): void {
    let number = 1;
    while (this.taken(`var${number}`)) number++;
    this.declare(`var${number}`);
  }

  // A new variable of this name, if it is free.
  declare(name: string, type: VariableType = "BOOL"): void {
    if (!isName(name)) return this.refuse("badName");
    if (this.taken(name)) return this.refuse("duplicateName");
    const variables: Variable[] = [...this.project.variables, { name, type }];
    this.commit({ project: { ...this.project, variables } });
  }

  // patch: the keys to change; undefined, "" or false takes one away.
  changeVariable(index: number, patch: Partial<Variable>): void {
    const former = this.project.variables[index];
    if (former === undefined) return;
    // The type of a point of the board is that of its address.
    const retyped = patch.type !== undefined && patch.type !== former.type;
    if (retyped && former.address !== undefined && patch.address === undefined) {
      return this.refuse("badAddress");
    }
    const next: Record<string, unknown> = { ...former, ...patch };
    for (const key of ["address", "initial", "retain", "access", "comment"]) {
      const value = next[key];
      const empty =
        value === undefined ||
        value === "" ||
        (key === "retain" && !value) ||
        (key === "access" && value === "internal");
      if (key in next && empty) delete next[key];
    }
    // A point of the board has the type of its area, and no value of its own.
    if (typeof patch.address === "string" && patch.address !== "") {
      const point = parseAddress(patch.address);
      if (point !== null) {
        next.type = point.area.length === 2 ? "INT" : "BOOL";
        delete next.initial;
        delete next.retain;
      }
    } else if (retyped) {
      if (!fits(next.initial as Operand | undefined, patch.type!)) delete next.initial;
    }
    // An input of the board can only be read from outside.
    const input = typeof next.address === "string" && /^%I/.test(next.address);
    if (input && next.access === "readwrite") {
      if (patch.access === "readwrite") return this.refuse("badAccess");
      next.access = "read";
    }
    const changed = next as unknown as Variable;
    let renamed = false;
    if (changed.name !== former.name) {
      if (this.taken(changed.name, former.name)) return this.refuse("duplicateName");
      renamed = true;
    }
    const variables = this.project.variables.map((v, i) => (i === index ? changed : v));
    let project: Project = { ...this.project, variables };
    if (renamed && isName(changed.name)) {
      project = renameOperands(project, former.name, changed.name, false);
    }
    this.commit({ project });
  }

  removeVariable(index: number): void {
    if (this.project.variables[index] === undefined) return;
    const variables = this.project.variables.filter((_, i) => i !== index);
    this.commit({ project: { ...this.project, variables } });
  }

  undo(): void {
    this.travel(this.past, this.future);
  }

  redo(): void {
    this.travel(this.future, this.past);
  }

  private travel(from: State[], to: State[]): void {
    const state = from.pop();
    if (state === undefined) return;
    to.push(this.state);
    this.state = state;
    this.refused = null;
    this.removed = [];
    this.saved(state.project);
    this.tell();
  }

  private networks(): Network[] {
    return networksOf(this.project.programs[this.program]!);
  }

  private withProgram(patch: Partial<Omit<LadderProgram, "language">>): Project {
    const programs = this.project.programs.map((program, i) =>
      i === this.program ? ({ ...program, ...patch } as Program) : program,
    );
    return { ...this.project, programs };
  }

  private withNetwork(index: number, network: Network): Project {
    return this.withProgram({
      networks: this.networks().map((former, i) => (i === index ? network : former)),
    });
  }

  // A change of the network of the selection.
  private edit(
    change: (network: Network, selection: Selection | null) => Edit,
    needsSelection: boolean,
  ): void {
    const { selection } = this;
    if (needsSelection && selection === null) return;
    const index = selection!.network;
    const edit = change(this.networks()[index]!, selection);
    if (edit.network === this.networks()[index]) return;
    this.commit({
      project: this.withNetwork(index, edit.network),
      selection: edit.selection === null ? null : { network: index, ...edit.selection },
    });
  }

  private commit(patch: Partial<State> & { project: Project }): void {
    const shape = checkShape(patch.project);
    if (shape.length > 0) return this.refuse(shape[0]!.code);
    this.past.push(this.state);
    if (this.past.length > kHistory) this.past.shift();
    this.future = [];
    this.state = { ...this.state, ...patch };
    this.refused = null;
    this.removed = [];
    this.saved(patch.project);
    this.tell();
  }

  // A change of what is shown, which is no change of the project.
  private look(patch: Partial<State>): void {
    this.state = { ...this.state, ...patch };
    this.refused = null;
    this.removed = [];
    this.tell();
  }

  private refuse(code: ErrorCode): void {
    this.refused = code;
    this.tell();
  }

  private tell(): void {
    for (const listener of this.listeners) listener();
  }

  // True if a variable, a step or an instance has this name, apart from `own`.
  private taken(name: string, own?: string): boolean {
    const wanted = name.toLowerCase();
    if (wanted === own?.toLowerCase()) return false;
    const step = stepOf(name);
    return (
      (step !== null && stepNumbers(this.project).includes(step)) ||
      this.project.variables.some((v) => v.name.toLowerCase() === wanted) ||
      instancesOf(this.project).some((held) => held.name.toLowerCase() === wanted)
    );
  }

  // A name that nothing has, made from a type.
  freeName(type: string): string {
    let number = 1;
    while (this.taken(`${type}${number}`)) number++;
    return `${type}${number}`;
  }
}

// True if a value may be the initial one of this type.
function fits(value: Operand | undefined, type: VariableType): boolean {
  const variables = [{ name: "x", type, initial: value }];
  const project = { format: 1, name: "", board: "b", variables, programs: [] };
  return checkShape(project).length === 0;
}

// The blocks of the networks and the calls of the charts: the instances of a project.
function instancesOf(project: Project): (Block | CallAction)[] {
  const found: (Block | CallAction)[] = [];
  const walk = (element: Element) => {
    if (element.kind === "block") found.push(element);
    else if (element.kind === "series") element.items.forEach(walk);
    else if (element.kind === "parallel") element.branches.forEach(walk);
  };
  for (const program of project.programs) {
    for (const network of networksOf(program)) {
      walk(network.logic);
      for (const output of network.outputs) if (output.when !== undefined) walk(output.when);
    }
    if (program.language !== "grafcet") continue;
    for (const { step } of flatten(program.chart).steps) {
      for (const action of step.actions ?? []) {
        if (action.kind === "call") found.push(action);
      }
    }
  }
  return found;
}

// The project with every block and call of its programs changed by `changed`.
function withInstances(
  project: Project,
  changed: <T extends Block | CallAction>(instance: T) => T,
): Project {
  const element = (node: Element): Element => {
    if (node.kind === "block") return changed(node);
    if (node.kind === "series") return { ...node, items: node.items.map(element) };
    if (node.kind === "parallel") return { ...node, branches: node.branches.map(element) };
    return node;
  };
  const part = (held: Part): Part => {
    if (held.kind === "choice" || held.kind === "parallel") {
      return { ...held, branches: held.branches.map((branch) => branch.map(part)) };
    }
    if (held.kind !== "step" || held.actions === undefined) return held;
    const actions = held.actions.map((action) =>
      action.kind === "call" ? changed(action) : action,
    );
    return { ...held, actions };
  };
  const programs = project.programs.map((program): Program =>
    program.language === "grafcet"
      ? { ...program, chart: program.chart.map(part) }
      : {
          ...program,
          networks: program.networks.map((network) => ({
            ...network,
            logic: element(network.logic),
            outputs: network.outputs.map((output) =>
              output.when === undefined ? output : { ...output, when: element(output.when) },
            ),
          })),
        },
  );
  return { ...project, programs };
}

// The project with the calls of a box under its new name.
function retyped(project: Project, from: string, to: string): Project {
  const wanted = from.toLowerCase();
  return withInstances(project, (held) =>
    held.type.toLowerCase() === wanted ? { ...held, type: to } : held,
  );
}

// The project with a pin of a box under its new name: in its calls, and in what reads the
// pin of an instance.
function repinned(project: Project, type: string, from: string, to: string): Project {
  const called = instancesOf(project).filter(
    (held) => held.type.toLowerCase() === type.toLowerCase(),
  );
  const wanted = from.toLowerCase();
  let next = withInstances(project, (held) => {
    if (held.type.toLowerCase() !== type.toLowerCase()) return held;
    const pins = Object.fromEntries(
      Object.entries(held.pins).map(([pin, operand]) => [
        pin.toLowerCase() === wanted ? to : pin,
        operand,
      ]),
    );
    return { ...held, pins };
  });
  for (const { name } of called) {
    next = renameOperands(next, `${name}.${from}`, `${name}.${to}`, true);
  }
  return next;
}

// The numbers of the steps of every chart, each as often as it is used.
function stepNumbers(project: Project): number[] {
  return project.programs.flatMap((program) =>
    program.language === "grafcet"
      ? flatten(program.chart).steps.map(({ step }) => step.number)
      : [],
  );
}

// The project with a step known under another number: its jumps, and what reads it.
function renumber(project: Project, from: number, to: number): Project {
  const part = (held: Part): Part => {
    if (held.kind === "jump") return held.step === from ? { ...held, step: to } : held;
    if (held.kind !== "choice" && held.kind !== "parallel") return held;
    return { ...held, branches: held.branches.map((branch) => branch.map(part)) };
  };
  const named = renameOperands(project, `X${from}`, `X${to}`, false);
  const programs = named.programs.map((program) =>
    program.language === "grafcet"
      ? { ...program, chart: program.chart.map(part) }
      : program,
  );
  return { ...named, programs };
}

// The project with a name changed in every operand: of a variable ("name"), or of a block
// instance ("name.pin").
function renameOperands(
  project: Project,
  from: string,
  to: string,
  instance: boolean,
): Project {
  const wanted = from.toLowerCase();
  const renamed = <T extends Operand>(operand: T): T => {
    if (typeof operand !== "string") return operand;
    // One pin of one instance, written "name.pin".
    if (from.includes(".")) {
      return (operand.toLowerCase() === wanted ? to : operand) as T;
    }
    const [name, pin] = operand.split(".") as [string, string?];
    if (name.toLowerCase() !== wanted || (pin !== undefined) !== instance) return operand;
    return (pin === undefined ? to : `${to}.${pin}`) as T;
  };
  const element = (node: Element): Element => {
    switch (node.kind) {
      case "contact":
        return { ...node, operand: renamed(node.operand) };
      case "compare":
        return { ...node, left: renamed(node.left), right: renamed(node.right) };
      case "block": {
        const pins = Object.fromEntries(
          Object.entries(node.pins).map(([pin, operand]) => [pin, renamed(operand)]),
        );
        return { ...node, pins };
      }
      case "series":
        return { ...node, items: node.items.map(element) };
      default:
        return { ...node, branches: node.branches.map(element) };
    }
  };
  const rewired = (network: Network): Network => ({
    ...network,
    logic: element(network.logic),
    outputs: network.outputs.map((output) => ({
      ...output,
      target: renamed(output.target),
      ...(output.when === undefined ? {} : { when: element(output.when) }),
    })),
  });
  const text = (condition: string) => renameInCondition(condition, from, to, instance);
  const part = (held: Part): Part => {
    switch (held.kind) {
      case "step": {
        if (held.actions === undefined) return held;
        const actions = held.actions.map((action) => {
          if (action.kind === "call") {
            const pins = Object.fromEntries(
              Object.entries(action.pins).map(([pin, operand]) => [pin, renamed(operand)]),
            );
            const name = instance && action.name.toLowerCase() === from.toLowerCase();
            return { ...action, pins, ...(name ? { name: to } : {}) };
          }
          return {
            ...action,
            target: renamed(action.target),
            ...(action.kind === "continuous" && action.when !== undefined
              ? { when: text(action.when) }
              : {}),
          };
        });
        return { ...held, actions };
      }
      case "transition":
        return { ...held, condition: text(held.condition) };
      case "jump":
        return held;
      default:
        return { ...held, branches: held.branches.map((branch) => branch.map(part)) };
    }
  };
  const programs = project.programs.map((program) =>
    program.language === "ladder"
      ? { ...program, networks: program.networks.map(rewired) }
      : { ...program, chart: program.chart.map(part) },
  );
  return { ...project, programs };
}
