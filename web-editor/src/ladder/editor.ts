// The project being edited, what is selected in it, and the way back. No drawing here.
//
// A change that would give a project the page could not hold is dropped, and `refused`
// says why. Anything else is kept, finished or not: errors() lists what is left.
import type { BlockType } from "../compiler/catalog.ts";
import { compile } from "../compiler/compile.ts";
import type { BoardPoints, CompileResult } from "../compiler/compile.ts";
import { isName, networksOf, parseAddress } from "../model/project.ts";
import type {
  Block,
  Coil,
  Element,
  LadderProgram,
  Network,
  Operand,
  Program,
  Project,
  Variable,
  VariableType,
} from "../model/project.ts";
import { checkShape } from "../model/project_check.ts";
import type { ErrorCode, ProjectError } from "../model/project_check.ts";
import { emptyNetwork, emptyProgram } from "./draft.ts";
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
  selection: Spot | null;
}

export class Editor {
  readonly context: Context;
  refused: ErrorCode | null = null;
  private state: State;
  private past: State[] = [];
  private future: State[] = [];
  private readonly saved: (project: Project) => void;
  private readonly listeners: (() => void)[] = [];
  private compiled: { project: Project; result: CompileResult } | null = null;

  // saved: told of every new project, to keep it.
  constructor(project: Project, context: Context, saved: (project: Project) => void) {
    this.state = { project, program: 0, selection: null };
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
    this.commit({ project, program: 0, selection: null });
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
    this.look({ selection });
  }

  deselect(): void {
    this.look({ selection: null });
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
    this.edit((network, selection) => remove(network, selection!), true);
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

  selectProgram(index: number): void {
    if (this.project.programs[index] === undefined || index === this.program) return;
    this.look({ program: index, selection: null });
  }

  addProgram(): void {
    const names = new Set(this.project.programs.map((p) => p.name.toLowerCase()));
    let number = this.project.programs.length + 1;
    while (names.has(`program${number}`)) number++;
    const programs = [...this.project.programs, emptyProgram(`Program${number}`)];
    this.commit({
      project: { ...this.project, programs },
      program: programs.length - 1,
      selection: null,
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
    for (const key of ["address", "initial", "retain", "comment"]) {
      const value = next[key];
      const empty = value === undefined || value === "" || (key === "retain" && !value);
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
    this.saved(patch.project);
    this.tell();
  }

  // A change of what is shown, which is no change of the project.
  private look(patch: Partial<State>): void {
    this.state = { ...this.state, ...patch };
    this.refused = null;
    this.tell();
  }

  private refuse(code: ErrorCode): void {
    this.refused = code;
    this.tell();
  }

  private tell(): void {
    for (const listener of this.listeners) listener();
  }

  // True if a variable or a block instance has this name, apart from `own`.
  private taken(name: string, own?: string): boolean {
    const wanted = name.toLowerCase();
    if (wanted === own?.toLowerCase()) return false;
    return (
      this.project.variables.some((v) => v.name.toLowerCase() === wanted) ||
      blocksOf(this.project).some((block) => block.name.toLowerCase() === wanted)
    );
  }

  private freeName(type: string): string {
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

function blocksOf(project: Project): Block[] {
  const found: Block[] = [];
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
  }
  return found;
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
  const programs = project.programs.map((program) =>
    program.language === "ladder"
      ? { ...program, networks: program.networks.map(rewired) }
      : program,
  );
  return { ...project, programs };
}
