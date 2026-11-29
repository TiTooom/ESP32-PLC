// The check of a project from a file or from the board. It never throws: it lists what is
// wrong, with its place. What depends on the blocks of the board is left to the compiler.
import {
  isName,
  kMaxDepth,
  kMaxElements,
  kMaxErrors,
  kMaxNameBytes,
  kMaxNetworks,
  kMaxPrograms,
  kMaxVariables,
  kProjectFormat,
  parseAddress,
} from "./project.ts";
import type { Project, VariableType } from "./project.ts";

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
]);

// What a name of the project stands for. Names are kept in lower case.
interface Declared {
  type?: VariableType; // of a variable; a block instance has none
  input?: boolean; // a point of the board that is only read
}

class Check {
  readonly errors: ProjectError[] = [];
  private readonly names = new Map<string, Declared>();
  private program: string | undefined;
  private network: number | undefined;
  private elements = 0;
  private networks = 0;
  private readonly instances = new Set<string>();
  private readonly shapeOnly: boolean;

  constructor(shapeOnly = false) {
    this.shapeOnly = shapeOnly;
  }

  fail(code: ErrorCode, at: string, detail?: string): void {
    // The others must not fill the list.
    if (this.shapeOnly && !kShape.has(code)) return;
    if (this.errors.length >= kMaxErrors) return;
    const error: ProjectError = { code, at };
    if (this.program !== undefined) error.program = this.program;
    if (this.network !== undefined) error.network = this.network;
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
    const programs = this.list(project.programs, "programs", kMaxPrograms);
    // An operand may name an instance declared further on: they are all noted first.
    this.collectBlocks(programs);
    const taken = new Set<string>();
    programs.forEach((program, i) => this.checkProgram(program, `programs[${i}]`, taken));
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
    });
  }

  // Notes the block instances of every network. Walks without recursion: the depth is
  // judged later.
  private collectBlocks(programs: unknown[]): void {
    const waiting: unknown[] = [...programs];
    for (let seen = 0; waiting.length > 0 && seen < 8 * kMaxElements; seen++) {
      const value = waiting.pop();
      if (typeof value !== "object" || value === null) continue;
      const node = value as Record_;
      if (node.kind === "block" && typeof node.name === "string") {
        const key = node.name.toLowerCase();
        if (!this.names.has(key)) this.names.set(key, {});
      }
      for (const child of Object.values(node)) {
        if (typeof child === "object" && child !== null) waiting.push(child);
      }
    }
  }

  private checkProgram(value: unknown, at: string, taken: Set<string>): void {
    const program = this.object(value, at, ["name", "language", "networks"]);
    if (program === null) return;
    const name = program.name;
    if (typeof name !== "string" || !isName(name)) {
      this.fail("badName", `${at}.name`);
    } else if (taken.has(name.toLowerCase())) {
      this.fail("duplicateName", `${at}.name`, name);
    } else {
      taken.add(name.toLowerCase());
    }
    if (program.language !== "ladder") this.fail("badLanguage", `${at}.language`);
    const networks = this.list(program.networks, `${at}.networks`, kMaxNetworks);
    this.program = typeof name === "string" ? name.slice(0, 64) : "";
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
    this.fail(this.shapeOnly ? "badShape" : "badOperand", at);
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
    const found = this.named(target, `${at}.target`);
    if (found === null) return;
    if (found.type === undefined || found.input === true) {
      this.fail("notWritable", `${at}.target`, target);
    } else if (found.type !== "BOOL") {
      this.fail("notBoolean", `${at}.target`, target);
    }
  }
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
  const check = new Check(true);
  check.root(value);
  return check.errors;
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
