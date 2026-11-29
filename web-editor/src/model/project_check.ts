// The check of a project from a file or from the board. It never throws: it lists what is
// wrong, with its place. What depends on the blocks of the board is left to the compiler.
import { isBoxName, kMaxCode } from "../compiler/box_language.ts";
import { kStandardBlocks } from "../compiler/catalog.ts";
import { isFault, kMaxCondition, parseCondition, usesOf } from "./condition.ts";
import {
  kMaxLoopLimit,
  isName,
  kMaxActions,
  kMaxBoxes,
  kMaxBoxPins,
  kMaxBoxValues,
  kMaxBranches,
  kMaxChartDepth,
  kMaxDepth,
  kMaxElements,
  kMaxErrors,
  kMaxNameBytes,
  kMaxNetworks,
  kMaxPrograms,
  kMaxStepNumber,
  kMaxSteps,
  kMaxVariables,
  kProjectFormat,
  parseAddress,
} from "./project.ts";
import type { Part, Project, VariableType } from "./project.ts";

// Translated by the editor.
export type ErrorCode =
  | "notJson"
  | "badFormat"
  | "badShape"
  | "unknownKey"
  | "tooMany"
  | "tooDeep"
  | "badName"
  | "duplicateName"
  | "badType"
  | "badAddress"
  | "duplicateAddress"
  | "badInitial"
  | "badRetain"
  | "badAccess"
  | "badLanguage"
  | "badElement"
  | "emptyBranch"
  | "badOperand"
  | "unknownName"
  | "notBoolean"
  | "notWritable"
  // Of a GRAFCET.
  | "badSequence"
  | "badStep"
  | "duplicateStep"
  | "unknownStep"
  | "badJump"
  | "noInitialStep"
  | "badInitialStep"
  | "conflictingAction"
  | "badCondition"
  // Of the code of a box.
  | "badSyntax"
  | "badLoop"
  | "badLimit"
  | "badSwitch"
  | "badBreak"
  | "badCall"
  | "divisionByZero"
  // Of the editor.
  | "cannotRemove"
  | "hasMemory"
  // From the compiler.
  | "noSuchPoint"
  | "notSupported"
  | "unknownBlock"
  | "unknownPin"
  | "powerPin"
  | "missingPin"
  | "typeMismatch"
  | "notReadable"
  | "tooComplex"
  | "tooLarge"
  | "badCatalog";

export interface ProjectError {
  code: ErrorCode;
  program?: string;
  network?: number; // from 0, in its program
  box?: string; // the code box that holds the error
  line?: number; // of its code, from 1
  column?: number;
  at: string; // path of the faulty value, from the network or else from the root
  detail?: string;
}

export interface CheckResult {
  project: Project | null; // null with any error
  errors: ProjectError[];
}

type Record_ = Record<string, unknown>;

const kTypes: readonly string[] = ["BOOL", "INT", "DINT", "REAL", "TIME"];
const kComparisons: readonly unknown[] = ["=", "<>", "<", "<=", ">", ">="];
const kAccess: readonly unknown[] = ["internal", "read", "readwrite"];
const kMaxInt32 = 2147483647;
// Characters, so that no project can fill the memory of the browser or of the page.
const kMaxComment = 1000;
const kMaxTitle = 200; // name of a project, identifier of a board
const kMaxOperand = 100;
const kMaxPins = 16; // of a block
const kMaxReal = 3.4028234663852886e38;

// What makes a project impossible to show and to change. Any other error is one of a
// program being written: a name not declared yet, an operand left empty.
const kStandard: ReadonlySet<string> = new Set(
  kStandardBlocks.map((block) => block.type.toLowerCase()),
);
const kDirections: readonly unknown[] = ["in", "out", "memory"];
const kBoxKinds: readonly unknown[] = ["action", "function", "block"];

const kShape: ReadonlySet<ErrorCode> = new Set([
  "badFormat",
  "badShape",
  "unknownKey",
  "tooMany",
  "tooDeep",
  "badName",
  "badType",
  "badAddress",
  "badInitial",
  "badRetain",
  "badAccess",
  "badLanguage",
  "badElement",
  "badStep",
]);

// What a name of the project stands for. Names are kept in lower case.
interface Declared {
  type?: VariableType; // of a variable or a step; a block instance has none
  input?: boolean; // only read: a point of the board, or a step
  address?: string; // of a variable on a point of the board
}

// What the order of a sequence depends on. closed: nothing comes after it.
interface Found {
  kind: "step" | "transition" | "choice" | "parallel" | "jump";
  closed: boolean;
}

// Where a sequence stands in a chart.
type Context = "main" | "choice" | "parallel";

// What is gathered along a chart, to be judged once it is whole.
interface Chart {
  // The scope of a step or a jump: the branch running with others that holds it, if any.
  steps: Map<number, string>;
  jumps: { step: number; scope: string; at: string }[];
  targets: Map<string, boolean>; // true for a target held by continuous actions
  found: number; // steps
  initial: boolean;
}

// True if a part of this kind may come right after the one before.
function follows(before: Found, kind: Found["kind"]): boolean {
  switch (before.kind) {
    case "step":
      return kind === "transition" || kind === "choice";
    case "transition":
      return kind === "step" || kind === "parallel" || kind === "jump";
    case "parallel":
      return kind === "transition";
    case "choice":
      return !before.closed && kind === "step";
    default:
      return false;
  }
}

// True if a sequence may end with this part.
function ends(last: Found, context: Context): boolean {
  if (context === "parallel") return last.kind === "step";
  const open = context === "main" ? "step" : "transition";
  return last.kind === open || last.closed;
}

// True for a number that a box may give as the limit of its loops.
export const isLoopLimit = (value: unknown): boolean =>
  Number.isInteger(value) && (value as number) >= 1 && (value as number) <= kMaxLoopLimit;

class Check {
  readonly errors: ProjectError[] = [];
  private readonly names = new Map<string, Declared>();
  private program: string | undefined;
  private network: number | undefined;
  private box: string | undefined;
  private elements = 0;
  private networks = 0;
  private steps = 0;
  private variables: ReadonlySet<string> = new Set(); // their names, in lower case
  private readonly numbers = new Set<number>(); // of the steps of every chart
  private readonly numbered = new Set<number>(); // those already checked
  private readonly instances = new Set<string>();
  // The only codes to report, or null for all.
  private readonly kept: ReadonlySet<ErrorCode> | null;

  constructor(kept: ReadonlySet<ErrorCode> | null = null) {
    this.kept = kept;
  }

  fail(code: ErrorCode, at: string, detail?: string): void {
    // The others must not fill the list.
    if (this.kept !== null && !this.kept.has(code)) return;
    if (this.errors.length >= kMaxErrors) return;
    const error: ProjectError = { code, at };
    if (this.program !== undefined) error.program = this.program;
    if (this.network !== undefined) error.network = this.network;
    if (this.box !== undefined) error.box = this.box;
    if (detail !== undefined) error.detail = detail;
    this.errors.push(error);
  }

  // The value as an object holding no other keys than these.
  private object(value: unknown, at: string, keys: readonly string[]): Record_ | null {
    if (typeof value !== "object" || value === null || Array.isArray(value)) {
      this.fail("badShape", at);
      return null;
    }
    for (const key of Object.keys(value)) {
      if (!keys.includes(key)) this.fail("unknownKey", join(at, key), key);
    }
    return value as Record_;
  }

  private list(value: unknown, at: string, limit: number): unknown[] {
    if (!Array.isArray(value)) {
      this.fail("badShape", at);
      return [];
    }
    if (value.length > limit) this.fail("tooMany", at);
    const kept = value.length > limit ? value.slice(0, limit) : value;
    // An entry that is not there would be skipped here and not by the compiler.
    for (let i = 0; i < kept.length; i++) {
      if (!Object.hasOwn(kept, i)) {
        this.fail("badShape", `${at}[${i}]`);
        return [];
      }
    }
    return kept;
  }

  private optional(value: unknown, type: "string" | "boolean", at: string): void {
    if (value !== undefined && typeof value !== type) this.fail("badShape", at);
  }

  private comment(value: unknown, at: string): void {
    this.optional(value, "string", at);
    this.bounded(value, kMaxComment, at);
  }

  private bounded(value: unknown, most: number, at: string): void {
    if (typeof value === "string" && value.length > most) this.fail("tooMany", at);
  }

  // Records a new name, which must differ from every other one whatever the case.
  private define(name: unknown, at: string, what: Declared): void {
    if (typeof name !== "string" || !isName(name)) {
      this.fail("badName", at, shown(name));
      return;
    }
    const key = name.toLowerCase();
    if (this.names.has(key)) this.fail("duplicateName", at, name);
    else this.names.set(key, what);
  }

  root(value: unknown): void {
    const project = this.object(value, "", [
      "format",
      "name",
      "board",
      "variables",
      "programs",
      "boxes",
    ]);
    if (project === null) return;
    if (project.format !== kProjectFormat) this.fail("badFormat", "format");
    if (typeof project.name !== "string") this.fail("badShape", "name");
    this.bounded(project.name, kMaxTitle, "name");
    this.bounded(project.board, kMaxTitle, "board");
    if (typeof project.board !== "string" || project.board === "") {
      this.fail("badShape", "board");
    }
    const addresses = new Set<string>();
    this.list(project.variables, "variables", kMaxVariables).forEach((variable, i) =>
      this.variable(variable, `variables[${i}]`, addresses),
    );
    if (project.boxes !== undefined) this.boxes(project.boxes);
    const programs = this.list(project.programs, "programs", kMaxPrograms);
    // An operand may name a step or an instance declared further on: they are all noted
    // first.
    this.variables = new Set(this.names.keys());
    this.collectSteps(programs);
    this.collectBlocks(programs);
    const taken = new Set<string>();
    programs.forEach((program, i) => this.checkProgram(program, `programs[${i}]`, taken));
  }

  // The form of the code boxes. Their code is judged by the compiler.
  private boxes(value: unknown): void {
    const taken = new Set<string>();
    this.list(value, "boxes", kMaxBoxes).forEach((held, i) => {
      const at = `boxes[${i}]`;
      const keys = ["name", "kind", "pins", "code", "loopLimit"];
      const box = this.object(held, at, keys);
      if (box === null) return;
      const { name, kind, code } = box;
      this.box = typeof name === "string" ? name.slice(0, 64) : "";
      if (typeof name !== "string" || !isName(name)) {
        this.fail("badName", `${at}.name`, shown(name));
      } else {
        const key = name.toLowerCase();
        // A box cannot take the name of a block of the engine.
        if (taken.has(key) || kStandard.has(key)) {
          this.fail("duplicateName", `${at}.name`, name);
        }
        taken.add(key);
      }
      if (!kBoxKinds.includes(kind)) this.fail("badElement", `${at}.kind`, shown(kind));
      if (typeof code !== "string") this.fail("badShape", `${at}.code`);
      this.bounded(code, kMaxCode, `${at}.code`);
      const limit = box.loopLimit;
      if (limit !== undefined && !isLoopLimit(limit)) {
        this.fail("badLimit", `${at}.loopLimit`);
      }
      this.boxPins(box.pins, `${at}.pins`, kind === "function");
      this.box = undefined;
    });
  }

  // forgetful: the box is a function, which keeps no value.
  private boxPins(value: unknown, at: string, forgetful: boolean): void {
    const names = new Set<string>();
    let wired = 0;
    this.list(value, at, kMaxBoxValues).forEach((held, i) => {
      const place = `${at}[${i}]`;
      const pin = this.object(held, place, ["name", "type", "direction", "initial"]);
      if (pin === null) return;
      const { name, type, direction, initial } = pin;
      if (typeof name !== "string" || !isName(name) || !isBoxName(name.toLowerCase())) {
        this.fail("badName", `${place}.name`, shown(name));
      } else if (names.has(name.toLowerCase())) {
        this.fail("duplicateName", `${place}.name`, name);
      } else {
        names.add(name.toLowerCase());
      }
      const typed = typeof type === "string" && kTypes.includes(type);
      if (!typed) this.fail("badType", `${place}.type`, shown(type));
      if (!kDirections.includes(direction) || (forgetful && direction === "memory")) {
        this.fail("badElement", `${place}.direction`, shown(direction));
      } else if (direction !== "memory" && ++wired === kMaxBoxPins + 1) {
        this.fail("tooMany", place);
      }
      if (initial !== undefined && typed) {
        const memory = direction === "memory" && !forgetful;
        if (!memory || !fits(initial, type as VariableType)) {
          this.fail("badInitial", `${place}.initial`);
        }
      }
    });
  }

  private variable(value: unknown, at: string, addresses: Set<string>): void {
    const variable = this.object(value, at, [
      "name",
      "type",
      "address",
      "initial",
      "retain",
      "access",
      "comment",
    ]);
    if (variable === null) return;
    const { type, address, initial, retain, access } = variable;
    const typed = typeof type === "string" && kTypes.includes(type);
    if (!typed) this.fail("badType", `${at}.type`, shown(type));
    let input = false;
    if (address !== undefined) {
      const point = typeof address === "string" ? parseAddress(address) : null;
      const wanted = point !== null && point.area.length === 2 ? "INT" : "BOOL";
      if (point === null || (typed && type !== wanted)) {
        this.fail("badAddress", `${at}.address`, shown(address));
      } else {
        input = point.area.startsWith("I");
        if (addresses.has(address as string)) {
          this.fail("duplicateAddress", `${at}.address`, address as string);
        }
        addresses.add(address as string);
      }
    }
    if (initial !== undefined && typed) {
      if (address !== undefined || !fits(initial, type as VariableType)) {
        this.fail("badInitial", `${at}.initial`);
      }
    }
    this.optional(retain, "boolean", `${at}.retain`);
    if (retain === true && address !== undefined) this.fail("badRetain", `${at}.retain`);
    if (access !== undefined && (!kAccess.includes(access) || (input && access === "readwrite"))) {
      this.fail("badAccess", `${at}.access`);
    }
    this.comment(variable.comment, `${at}.comment`);
    this.define(variable.name, `${at}.name`, {
      type: typed ? (type as VariableType) : "BOOL",
      input,
      address: typeof address === "string" ? address : undefined,
    });
  }

  // Calls told on every object the values hold. Walks without recursion: the depth is
  // judged later.
  private every(values: unknown[], told: (node: Record_) => void): void {
    const waiting = [...values];
    for (let seen = 0; waiting.length > 0 && seen < 8 * kMaxElements; seen++) {
      const value = waiting.pop();
      if (typeof value !== "object" || value === null) continue;
      const node = value as Record_;
      told(node);
      for (const child of Object.values(node)) {
        if (typeof child === "object" && child !== null) waiting.push(child);
      }
    }
  }

  // Notes the steps of every chart: a program reads them by their names.
  private collectSteps(programs: unknown[]): void {
    this.every(programs, ({ kind, number }) => {
      if (kind !== "step" || !isStepNumber(number)) return;
      this.numbers.add(number);
      const key = `x${number}`;
      if (!this.names.has(key)) this.names.set(key, { type: "BOOL", input: true });
    });
  }

  // Notes the block instances of every network.
  private collectBlocks(programs: unknown[]): void {
    this.every(programs, ({ kind, name }) => {
      if ((kind !== "block" && kind !== "call") || typeof name !== "string") return;
      const key = name.toLowerCase();
      if (!this.names.has(key)) this.names.set(key, {});
    });
  }

  private checkProgram(value: unknown, at: string, taken: Set<string>): void {
    const language = (value as Record_ | null | undefined)?.language;
    const body =
      language === "ladder" ? ["networks"] : language === "grafcet" ? ["chart"] : null;
    const keys = ["name", "language", ...(body ?? ["networks", "chart"])];
    const program = this.object(value, at, keys);
    if (program === null) return;
    const name = program.name;
    if (typeof name !== "string" || !isName(name)) {
      this.fail("badName", `${at}.name`);
    } else if (taken.has(name.toLowerCase())) {
      this.fail("duplicateName", `${at}.name`, name);
    } else {
      taken.add(name.toLowerCase());
    }
    if (body === null) {
      this.fail("badLanguage", `${at}.language`);
      return;
    }
    const label = typeof name === "string" ? name.slice(0, 64) : "";
    if (language === "grafcet") {
      if (!Array.isArray(program.chart)) {
        this.fail("badShape", `${at}.chart`);
        return;
      }
      this.program = label;
      this.checkChart(program.chart);
      this.program = undefined;
      return;
    }
    const networks = this.list(program.networks, `${at}.networks`, kMaxNetworks);
    this.program = label;
    networks.forEach((network, i) => {
      if (++this.networks > kMaxNetworks) {
        if (this.networks === kMaxNetworks + 1) this.fail("tooMany", "networks");
        return;
      }
      this.network = i;
      this.checkNetwork(network);
      this.network = undefined;
    });
    this.program = undefined;
  }

  checkChart(value: unknown[]): void {
    const chart: Chart = {
      steps: new Map(),
      jumps: [],
      targets: new Map(),
      found: 0,
      initial: false,
    };
    this.sequence(chart, value, "chart", 0, "main", "");
    if (chart.found > 0 && !chart.initial) this.fail("noInitialStep", "chart");
    for (const { step, scope, at } of chart.jumps) {
      const there = chart.steps.get(step);
      if (there === undefined) this.fail("unknownStep", at, `X${step}`);
      else if (there !== scope) this.fail("badJump", at, `X${step}`);
    }
  }

  // True if nothing comes after the sequence: it ends by leading elsewhere.
  private sequence(
    chart: Chart,
    value: unknown,
    at: string,
    depth: number,
    context: Context,
    scope: string,
  ): boolean {
    const found = this.list(value, at, kMaxElements).map((part, i) =>
      this.part(chart, part, `${at}[${i}]`, depth, scope),
    );
    if (!Array.isArray(value)) return false;
    const wrong = misplaced(found, context);
    if (wrong !== null) this.fail("badSequence", wrong < 0 ? at : `${at}[${wrong}]`);
    return found.at(-1)?.closed === true;
  }

  // What the order of a sequence needs to know of a part, or null if it is none.
  private part(
    chart: Chart,
    value: unknown,
    at: string,
    depth: number,
    scope: string,
  ): Found | null {
    if (!this.count(at)) return null;
    if (typeof value !== "object" || value === null || Array.isArray(value)) {
      this.fail("badShape", at);
      return null;
    }
    const kind = (value as Record_).kind;
    const keys: Record<string, string[]> = {
      step: ["kind", "number", "initial", "actions", "comment"],
      transition: ["kind", "condition", "comment"],
      choice: ["kind", "branches"],
      parallel: ["kind", "branches"],
      jump: ["kind", "step"],
    };
    if (typeof kind !== "string" || !Object.hasOwn(keys, kind)) {
      this.fail("badElement", at, shown(kind));
      return null;
    }
    const part = this.object(value, at, keys[kind]!)!;
    let closed = false;
    switch (kind) {
      case "step":
        this.step(chart, part, at, scope);
        break;
      case "transition":
        this.comment(part.comment, `${at}.comment`);
        this.condition(part.condition, `${at}.condition`);
        break;
      case "jump":
        closed = true;
        if (!isStepNumber(part.step)) {
          this.fail(typeof part.step === "number" ? "badStep" : "badShape", `${at}.step`);
        } else {
          chart.jumps.push({ step: part.step, scope, at: `${at}.step` });
        }
        break;
      default: {
        if (depth === kMaxChartDepth) {
          this.fail("tooDeep", at);
          return null;
        }
        const branches = this.list(part.branches, `${at}.branches`, kMaxBranches);
        if (Array.isArray(part.branches) && branches.length < 2) {
          this.fail("badShape", `${at}.branches`);
        }
        const together = kind === "parallel";
        const gone = branches.map((branch, i) => {
          const place = `${at}.branches[${i}]`;
          const context = together ? "parallel" : "choice";
          const held = together ? place : scope;
          return this.sequence(chart, branch, place, depth + 1, context, held);
        });
        closed = !together && gone.length > 0 && gone.every(Boolean);
      }
    }
    return { kind: kind as Found["kind"], closed };
  }

  private step(chart: Chart, step: Record_, at: string, scope: string): void {
    if (++this.steps === kMaxSteps + 1) this.fail("tooMany", at);
    chart.found++;
    const { number, initial } = step;
    this.optional(initial, "boolean", `${at}.initial`);
    // A second one, or one among sequences that run together, would double the activity
    // of the chart or leave a synchronization waiting for ever.
    if (initial === true) {
      if (chart.initial || scope !== "") this.fail("badInitialStep", `${at}.initial`);
      chart.initial = true;
    }
    this.comment(step.comment, `${at}.comment`);
    if (!isStepNumber(number)) {
      this.fail(typeof number === "number" ? "badStep" : "badShape", `${at}.number`);
    } else if (this.numbered.has(number)) {
      this.fail("duplicateStep", `${at}.number`, `X${number}`);
    } else {
      this.numbered.add(number);
      chart.steps.set(number, scope);
      if (this.variables.has(`x${number}`)) {
        this.fail("duplicateName", `${at}.number`, `X${number}`);
      }
    }
    if (step.actions === undefined) return;
    this.list(step.actions, `${at}.actions`, kMaxActions).forEach((action, i) =>
      this.action(chart, action, `${at}.actions[${i}]`),
    );
  }

  private action(chart: Chart, value: unknown, at: string): void {
    if (!this.count(at)) return;
    const kind = (value as Record_ | null | undefined)?.kind;
    if (kind === "call") {
      this.call(value, at);
      return;
    }
    const held = kind === "continuous";
    const known = held || kind === "set" || kind === "reset";
    const further = !known ? ["when", "on"] : held ? ["when"] : ["on"];
    const action = this.object(value, at, ["kind", "target", ...further]);
    if (action === null) return;
    if (!known) {
      this.fail("badElement", `${at}.kind`, shown(kind));
    } else if (held) {
      if (action.when !== undefined) this.condition(action.when, `${at}.when`);
    } else if (action.on !== "activation" && action.on !== "deactivation") {
      this.fail("badElement", `${at}.on`);
    }
    const target = action.target;
    if (typeof target !== "string") {
      this.wrongOperand(`${at}.target`);
      return;
    }
    const found = this.written(target, `${at}.target`);
    if (found === null || !known) return;
    // A variable on a point of the board and the address of that point are one target.
    const key = (found.address ?? target).toLowerCase();
    if (chart.targets.get(key) === !held) {
      this.fail("conflictingAction", `${at}.target`, target);
    } else {
      chart.targets.set(key, held);
    }
  }

  private call(value: unknown, at: string): void {
    const call = this.object(value, at, ["kind", "type", "name", "pins", "on"]);
    if (call === null) return;
    const { on } = call;
    if (on !== undefined && on !== "activation" && on !== "deactivation") {
      this.fail("badElement", `${at}.on`);
    }
    this.block(call, at);
  }

  private condition(value: unknown, at: string): void {
    if (typeof value !== "string") {
      this.fail("badShape", at);
      return;
    }
    if (value.length > kMaxCondition) {
      this.fail("tooMany", at);
      return;
    }
    // Reading the text costs: not done when nothing it could find is wanted.
    if (this.kept !== null && !this.kept.has("badCondition")) return;
    const tree = parseCondition(value);
    if (isFault(tree)) {
      this.fail("badCondition", at, tree.at);
      return;
    }
    const uses = usesOf(tree);
    for (const name of uses.booleans) this.boolean(name, at);
    for (const name of uses.values) this.named(name, at);
    for (const step of uses.steps) {
      if (!this.numbers.has(step)) this.fail("unknownStep", at, `X${step}`);
    }
  }

  private checkNetwork(value: unknown): void {
    const network = this.object(value, "", ["comment", "logic", "outputs"]);
    if (network === null) return;
    this.comment(network.comment, "comment");
    this.element(network.logic, "logic", 1);
    const outputs = this.list(network.outputs, "outputs", kMaxElements);
    if (Array.isArray(network.outputs) && outputs.length === 0) {
      this.fail("badShape", "outputs");
    }
    outputs.forEach((output, i) => this.coil(output, `outputs[${i}]`));
  }

  // False once the project holds too many elements.
  private count(at: string): boolean {
    if (++this.elements <= kMaxElements) return true;
    if (this.elements === kMaxElements + 1) this.fail("tooMany", at);
    return false;
  }

  private element(value: unknown, at: string, depth: number): void {
    if (depth > kMaxDepth) {
      this.fail("tooDeep", at);
      return;
    }
    if (!this.count(at)) return;
    const kind = (value as Record_ | null | undefined)?.kind;
    const keys: Record<string, string[]> = {
      contact: ["kind", "operand", "negated"],
      compare: ["kind", "op", "left", "right"],
      block: ["kind", "type", "name", "pins"],
      series: ["kind", "items"],
      parallel: ["kind", "branches"],
    };
    if (typeof value !== "object" || value === null || Array.isArray(value)) {
      this.fail("badShape", at);
      return;
    }
    if (typeof kind !== "string" || !Object.hasOwn(keys, kind)) {
      this.fail("badElement", at, shown(kind));
      return;
    }
    const element = this.object(value, at, keys[kind]!)!;
    switch (kind) {
      case "contact":
        this.optional(element.negated, "boolean", `${at}.negated`);
        this.boolean(element.operand, `${at}.operand`);
        break;
      case "compare":
        if (!kComparisons.includes(element.op)) this.fail("badElement", `${at}.op`);
        this.operand(element.left, `${at}.left`);
        this.operand(element.right, `${at}.right`);
        break;
      case "block":
        this.block(element, at);
        break;
      case "series":
        this.list(element.items, `${at}.items`, kMaxElements).forEach((item, i) =>
          this.element(item, `${at}.items[${i}]`, depth + 1),
        );
        break;
      default: {
        const branches = this.list(element.branches, `${at}.branches`, kMaxElements);
        if (Array.isArray(element.branches) && branches.length < 2) {
          this.fail("badShape", `${at}.branches`);
        }
        branches.forEach((branch, i) => {
          const { kind: held, items } = (branch ?? {}) as Record_;
          if (held === "series" && Array.isArray(items) && items.length === 0) {
            this.fail("emptyBranch", `${at}.branches[${i}]`);
          }
          this.element(branch, `${at}.branches[${i}]`, depth + 1);
        });
      }
    }
  }

  private block(block: Record_, at: string): void {
    if (typeof block.type !== "string" || block.type === "") {
      this.fail("badShape", `${at}.type`);
    }
    this.bounded(block.type, kMaxNameBytes, `${at}.type`);
    const name = block.name;
    if (typeof name !== "string" || !isName(name)) {
      this.fail("badName", `${at}.name`);
    } else {
      // A variable of the same name, or a second instance of it.
      const key = name.toLowerCase();
      if (this.names.get(key)?.type !== undefined || this.instances.has(key)) {
        this.fail("duplicateName", `${at}.name`, name);
      }
      this.instances.add(key);
    }
    const pins = block.pins;
    if (typeof pins !== "object" || pins === null || Array.isArray(pins)) {
      this.fail("badShape", `${at}.pins`);
      return;
    }
    const named = Object.entries(pins);
    if (named.length > kMaxPins) this.fail("tooMany", `${at}.pins`);
    for (const [pin, operand] of named.slice(0, kMaxPins)) {
      this.bounded(pin, kMaxNameBytes, `${at}.pins`);
      this.operand(operand, `${at}.pins.${pin.slice(0, kMaxNameBytes)}`);
    }
  }

  // What a text operand names, or null once reported.
  private named(text: string, at: string): Declared | null {
    if (text.length > kMaxOperand) {
      this.fail("tooMany", at);
      return null;
    }
    if (text.startsWith("%")) {
      const point = parseAddress(text);
      if (point === null) {
        this.fail("badOperand", at, text.slice(0, 64));
        return null;
      }
      return {
        type: point.area.length === 2 ? "INT" : "BOOL",
        input: point.area.startsWith("I"),
      };
    }
    const parts = text.split(".");
    if (parts.length > 2 || !parts.every((part) => /^[A-Za-z_][A-Za-z0-9_]*$/.test(part))) {
      this.fail("badOperand", at, text.slice(0, 64));
      return null;
    }
    const found = this.names.get(parts[0]!.toLowerCase());
    // A pin belongs to an instance, and an instance is nothing without a pin.
    if (found === undefined || (parts.length === 2) !== (found.type === undefined)) {
      this.fail("unknownName", at, text.slice(0, 64));
      return null;
    }
    return found;
  }

  // A value that no operand can be.
  private wrongOperand(at: string): void {
    this.fail(this.kept === kShape ? "badShape" : "badOperand", at);
  }

  private operand(value: unknown, at: string): void {
    if (typeof value === "string") this.named(value, at);
    else if (typeof value !== "boolean" && !(typeof value === "number" && Number.isFinite(value))) {
      this.wrongOperand(at);
    }
  }

  // An operand read as a boolean. The type of a pin is known to the compiler only.
  private boolean(value: unknown, at: string): void {
    if (typeof value !== "string") {
      this.wrongOperand(at);
      return;
    }
    const found = this.named(value, at);
    if (found?.type !== undefined && found.type !== "BOOL") this.fail("notBoolean", at, value);
  }

  private coil(value: unknown, at: string): void {
    if (!this.count(at)) return;
    const kind = (value as Record_ | null | undefined)?.kind;
    const keys = ["kind", "target", "when", ...(kind === "coil" ? ["negated"] : [])];
    const coil = this.object(value, at, keys);
    if (coil === null) return;
    if (kind !== "coil" && kind !== "set" && kind !== "reset") {
      this.fail("badElement", `${at}.kind`, shown(kind));
    }
    this.optional(coil.negated, "boolean", `${at}.negated`);
    if (coil.when !== undefined) this.element(coil.when, `${at}.when`, 1);
    const target = coil.target;
    if (typeof target !== "string") {
      this.wrongOperand(`${at}.target`);
      return;
    }
    this.written(target, `${at}.target`);
  }

  // What a boolean written under this name is, or null once reported.
  private written(target: string, at: string): Declared | null {
    const found = this.named(target, at);
    if (found === null) return null;
    if (found.type === undefined || found.input === true) {
      this.fail("notWritable", at, target);
    } else if (found.type !== "BOOL") {
      this.fail("notBoolean", at, target);
    } else {
      return found;
    }
    return null;
  }
}

function isStepNumber(value: unknown): value is number {
  const whole = Number.isInteger(value);
  return whole && (value as number) >= 0 && (value as number) <= kMaxStepNumber;
}

// The first part that is not where it may be, -1 for an empty branch, or null. A part that
// is none is already reported: nothing is said about its neighbours.
function misplaced(found: (Found | null)[], context: Context): number | null {
  if (found.length === 0) return context === "main" ? null : -1;
  const wanted = context === "choice" ? "transition" : "step";
  if (found[0] && found[0].kind !== wanted) return 0;
  for (let i = 1; i < found.length; i++) {
    const before = found[i - 1];
    const part = found[i];
    if (before && part && !follows(before, part.kind)) return i;
  }
  const last = found.at(-1);
  return last && !ends(last, context) ? found.length - 1 : null;
}

// A faulty value for an error, without turning it into text: it may not bear it.
function shown(value: unknown): string {
  return typeof value === "string" ? value.slice(0, 64) : typeof value;
}

function join(at: string, key: string): string {
  return at === "" ? key.slice(0, 64) : `${at}.${key.slice(0, 64)}`;
}

function fits(value: unknown, type: VariableType): boolean {
  if (type === "BOOL") return typeof value === "boolean";
  if (typeof value !== "number" || !Number.isFinite(value)) return false;
  if (type === "REAL") return Math.abs(value) <= kMaxReal;
  if (!Number.isInteger(value)) return false;
  if (type === "INT") return value >= -32768 && value <= 32767;
  if (type === "TIME") return value >= 0 && value <= kMaxInt32;
  return value >= -kMaxInt32 - 1 && value <= kMaxInt32;
}

export function checkProject(value: unknown): CheckResult {
  const check = new Check();
  check.root(value);
  const errors = check.errors;
  return { project: errors.length === 0 ? (value as Project) : null, errors };
}

// The errors that keep an editor from holding a value as a project. None for a project
// still being written.
export function checkShape(value: unknown): ProjectError[] {
  const check = new Check(kShape);
  check.root(value);
  return check.errors;
}

// What is wrong in the order of a chart: where its parts stand, its initial step and where
// its jumps lead.
const kOrder: ReadonlySet<ErrorCode> = new Set([
  "badSequence",
  "badShape",
  "tooDeep",
  "tooMany",
  "badInitialStep",
  "badJump",
  "unknownStep",
]);

// The faults of order of a chart, whatever its names and conditions.
export function chartFaults(chart: Part[]): ErrorCode[] {
  const check = new Check(kOrder);
  check.checkChart(chart);
  return check.errors.map((error) => error.code);
}

export function parseProject(text: string): CheckResult {
  let value: unknown;
  try {
    value = JSON.parse(text);
  } catch {
    return { project: null, errors: [{ code: "notJson", at: "" }] };
  }
  return checkProject(value);
}
