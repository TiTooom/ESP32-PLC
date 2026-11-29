// What an operand of a project stands for: its type, and the instruction that reads it.
import { parseAddress } from "../model/project.ts";
import type { Comparison, Operand, VariableType } from "../model/project.ts";
import type { ErrorCode } from "../model/project_check.ts";
import { Area, Op } from "./binary.ts";
import type { Instruction } from "./binary.ts";
import type { BlockType, PinType } from "./catalog.ts";

// A constant has no type of its own until it is used.
export type Kind = VariableType | "integer" | "fraction";

export interface Value {
  kind: Kind;
  constant?: number; // as written, for a constant
  load: Instruction;
}

// A place that a program may write.
export interface Target {
  type: VariableType;
  area: number;
  index: number;
}

export interface Instance {
  index: number; // in the binary, for a block of the engine
  block: BlockType;
  cells?: number[]; // the data cell of each pin, for a code box
}

// Where a variable, a step or a point of the board lives.
export interface Stored {
  type: VariableType;
  area: keyof typeof kAreas;
  index: number;
  readOnly?: boolean; // a step: its chart alone writes it
}

export const kAreas = {
  I: Area.i,
  Q: Area.q,
  M: Area.m,
  IW: Area.iw,
  QW: Area.qw,
  D: Area.d,
};

const kMinInt32 = -2147483648;
const kMaxInt32 = 2147483647;

function instruction(op: number, a = 0, b = 0, c = 0): Instruction {
  return { op, a, b, c };
}

const realBits = (value: number) => new Int32Array(new Float32Array([value]).buffer)[0]!;

export function isFailure(result: object | ErrorCode): result is ErrorCode {
  return typeof result === "string";
}

// The pin of a block with this name, whatever the case, or -1.
export function pinOf(block: BlockType, name: string): number {
  const wanted = name.toLowerCase();
  return block.pins.findIndex((pin) => pin.name.toLowerCase() === wanted);
}

export class Names {
  private readonly variables: Map<string, Stored>; // by name in lower case
  private readonly instances: Map<string, Instance>; // the same
  private readonly point: (stored: Stored, operand: string) => void;

  // point: told of each address of the board that the program reaches.
  constructor(
    variables: Map<string, Stored>,
    instances: Map<string, Instance>,
    point: (stored: Stored, operand: string) => void,
  ) {
    this.variables = variables;
    this.instances = instances;
    this.point = point;
  }

  instance(name: string): Instance | undefined {
    return this.instances.get(name.toLowerCase());
  }

  private stored(text: string): Stored | undefined {
    if (!text.startsWith("%")) return this.variables.get(text.toLowerCase());
    const address = parseAddress(text);
    if (address === null) return undefined;
    const stored: Stored = {
      type: address.area.length === 2 ? "INT" : "BOOL",
      area: address.area,
      index: address.index,
    };
    this.point(stored, text);
    return stored;
  }

  value(operand: Operand): Value | ErrorCode {
    if (typeof operand === "boolean") {
      return { kind: "BOOL", constant: Number(operand), load: instruction(Op.push, 0, 0, Number(operand)) };
    }
    if (typeof operand === "number") {
      // A whole number that no integer type holds can only be a REAL.
      const whole =
        Number.isInteger(operand) && operand >= kMinInt32 && operand <= kMaxInt32;
      return {
        kind: whole ? "integer" : "fraction",
        constant: operand,
        load: instruction(Op.push, 0, 0, whole ? operand : realBits(operand)),
      };
    }
    const [name, member] = operand.split(".") as [string, string?];
    if (member !== undefined && !operand.startsWith("%")) {
      const instance = this.instance(name);
      if (instance === undefined) return "unknownName";
      const pin = pinOf(instance.block, member);
      if (pin < 0) return "unknownPin";
      const { type, direction } = instance.block.pins[pin]!;
      if (direction !== "out" || type === "STRING") return "notReadable";
      const cell = instance.cells?.[pin];
      const load =
        cell === undefined
          ? instruction(Op.getPin, pin, instance.index)
          : instruction(Op.load, Area.d, cell);
      return { kind: type, load };
    }
    const stored = this.stored(operand);
    if (stored === undefined) return "unknownName";
    return { kind: stored.type, load: instruction(Op.load, kAreas[stored.area], stored.index) };
  }

  target(operand: Operand): Target | ErrorCode {
    if (typeof operand !== "string" || operand.includes(".")) return "notWritable";
    const stored = this.stored(operand);
    if (stored === undefined) return "unknownName";
    const input = stored.area === "I" || stored.area === "IW";
    if (input || stored.readOnly === true) return "notWritable";
    return { type: stored.type, area: kAreas[stored.area], index: stored.index };
  }
}

// The instruction that gives a value to something of this type, or null if it cannot.
// Whole numbers go from the narrow type to the wide one only; nothing else is converted.
export function loadAs(value: Value, type: PinType): Instruction | null {
  const { kind, constant } = value;
  const within = (low: number, high: number) => constant! >= low && constant! <= high;
  switch (type) {
    case "BOOL":
      return kind === "BOOL" ? value.load : null;
    case "INT":
      return kind === "INT" || (kind === "integer" && within(-32768, 32767)) ? value.load : null;
    case "DINT":
      return kind === "INT" || kind === "DINT" || kind === "integer" ? value.load : null;
    case "TIME":
      return kind === "TIME" || (kind === "integer" && within(0, kMaxInt32)) ? value.load : null;
    case "REAL":
      if (kind === "REAL" || kind === "fraction") {
        return constant === undefined || Number.isFinite(Math.fround(constant)) ? value.load : null;
      }
      return kind === "integer" ? instruction(Op.push, 0, 0, realBits(constant!)) : null;
    default:
      return null;
  }
}

const kInteger: Record<Comparison, number> = {
  "=": Op.eq,
  "<>": Op.ne,
  "<": Op.lt,
  "<=": Op.le,
  ">": Op.gt,
  ">=": Op.ge,
};
const kReal: Record<Comparison, number> = {
  "=": Op.feq,
  "<>": Op.fne,
  "<": Op.flt,
  "<=": Op.fle,
  ">": Op.fgt,
  ">=": Op.fge,
};

// The instruction that compares two values of a type.
export const comparisonOp = (op: Comparison, type: PinType): number =>
  (type === "REAL" ? kReal : kInteger)[op];

// The type in which two values are compared, or null if they cannot be.
export function comparedAs(left: Value, right: Value): PinType | null {
  const kinds = [left.kind, right.kind];
  const typed = kinds.find((kind) => kind !== "integer" && kind !== "fraction") as
    | VariableType
    | undefined;
  let type: PinType = (typed as VariableType | undefined) ?? "DINT";
  if (typed === undefined && kinds.includes("fraction")) type = "REAL";
  if (type === "INT") type = "DINT";
  return loadAs(left, type) !== null && loadAs(right, type) !== null ? type : null;
}
