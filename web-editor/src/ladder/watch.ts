// What the live view asks the board about a program, and what the answers mean on its
// drawing. The pins of blocks are not in the memory of the board: they are not watched.
import type { CompileResult } from "../compiler/compile.ts";
import { networksOf, parseAddress } from "../model/project.ts";
import type { Element, Operand, Program, Variable } from "../model/project.ts";
import type { Node } from "./edit.ts";

const kMaxWatched = 64; // by the board

// operands, in lower case, and their addresses on the board, in the same order.
export interface Watched {
  operands: string[];
  addresses: string[];
  truncated: boolean; // the program holds more than the board watches
}

export function watched(program: Program, places: CompileResult["places"]): Watched {
  const byName = new Map(
    [...places].map(([name, place]) => [name.toLowerCase(), `${place.area}${place.index}`]),
  );
  const found = new Map<string, string>();
  let truncated = false;
  const note = (operand: Operand) => {
    if (typeof operand !== "string") return;
    const key = operand.toLowerCase();
    const point = operand.startsWith("%") ? parseAddress(operand.toUpperCase()) : null;
    const address = point === null ? byName.get(key) : `${point.area}${point.index}`;
    if (address === undefined || found.has(key)) return;
    if (found.size < kMaxWatched) found.set(key, address);
    else truncated = true;
  };
  const walk = (element: Element) => {
    if (element.kind === "contact") note(element.operand);
    else if (element.kind === "compare") [element.left, element.right].forEach(note);
    else if (element.kind === "block") Object.values(element.pins).forEach(note);
    else if (element.kind === "series") element.items.forEach(walk);
    else element.branches.forEach(walk);
  };
  for (const network of networksOf(program)) {
    walk(network.logic);
    for (const output of network.outputs) {
      if (output.when !== undefined) walk(output.when);
      note(output.target);
    }
  }
  return { operands: [...found.keys()], addresses: [...found.values()], truncated };
}

// The value of an operand, or undefined if it is not known.
export type Reading = (operand: Operand) => number | boolean | undefined;

const asReal = (bits: number) => new Float32Array(new Int32Array([bits]).buffer)[0]!;

// values: those of the operands watched, as the board gives them.
export function reading(
  variables: Variable[],
  operands: string[],
  values: number[],
): Reading {
  const types = new Map(variables.map((v) => [v.name.toLowerCase(), v.type]));
  const known = new Map<string, number | boolean>();
  operands.forEach((operand, i) => {
    const value = values[i];
    if (value === undefined) return;
    const point = /^%(i|q)\d/.test(operand);
    const type = types.get(operand) ?? (point ? "BOOL" : "INT");
    known.set(
      operand,
      type === "BOOL" ? value !== 0 : type === "REAL" ? asReal(value) : value,
    );
  });
  return (operand) =>
    typeof operand === "string" ? known.get(operand.toLowerCase()) : operand;
}

// True if a node is known to let the power through, or its coil's target to be true.
export function powered(node: Node, read: Reading): boolean {
  switch (node.kind) {
    case "contact": {
      const value = read(node.operand);
      return value !== undefined && Boolean(value) !== (node.negated === true);
    }
    case "compare": {
      const left = read(node.left);
      const right = read(node.right);
      if (left === undefined || right === undefined) return false;
      const [a, b] = [Number(left), Number(right)];
      const holds = {
        "=": a === b,
        "<>": a !== b,
        "<": a < b,
        "<=": a <= b,
        ">": a > b,
        ">=": a >= b,
      };
      return holds[node.op];
    }
    case "coil":
    case "set":
    case "reset":
      return read(node.target) === true;
    default:
      return false;
  }
}

export function formatValue(value: number | boolean): string {
  if (typeof value === "boolean") return String(value).toUpperCase();
  return String(Number.isInteger(value) ? value : Number(value.toPrecision(6)));
}
