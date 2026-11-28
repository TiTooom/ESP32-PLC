// The source of a program: what the editor shows, saves and compiles
// (docs/project-format.md).

export const kProjectFormat = 1;

export const kMaxNameBytes = 47; // of the program format
export const kMaxVariables = 256; // each may become a symbol of the binary
export const kMaxPrograms = 32;
export const kMaxNetworks = 500; // in a project
export const kMaxElements = 4000; // in a project
export const kMaxDepth = 32; // of the elements of a network
export const kMaxErrors = 100;

export const kBits = 256; // inputs, and outputs
export const kWords = 64;

export type VariableType = "BOOL" | "INT" | "DINT" | "REAL" | "TIME";
export type Access = "internal" | "read" | "readwrite";

export interface Variable {
  name: string;
  type: VariableType;
  // A point of the board: %I0, %Q3, %IW0, %QW1. Without it, a value of the program.
  address?: string;
  initial?: boolean | number; // TIME in milliseconds
  retain?: boolean;
  access?: Access;
  comment?: string;
}

// A variable, a point of the board, a pin of a block instance ("Delay.Q"), or a constant.
export type Operand = string | number | boolean;

export type Comparison = "=" | "<>" | "<" | "<=" | ">" | ">=";

export interface Contact {
  kind: "contact";
  operand: string;
  negated?: boolean;
}

export interface Compare {
  kind: "compare";
  op: Comparison;
  left: Operand;
  right: Operand;
}

// A block receives the power of the rung on its first boolean input and passes on that of
// its first boolean output. Its other pins are named here.
export interface Block {
  kind: "block";
  type: string;
  name: string; // of the instance
  pins: Record<string, Operand>;
}

export interface Series {
  kind: "series";
  items: Element[]; // none: a wire
}

export interface Parallel {
  kind: "parallel";
  branches: Element[]; // two at least
}

export type Element = Contact | Compare | Block | Series | Parallel;

export interface Coil {
  kind: "coil" | "set" | "reset";
  target: string;
  negated?: boolean; // coil only
  when?: Element; // a further condition of this output
}

export interface Network {
  comment?: string;
  logic: Element;
  outputs: Coil[]; // one at least
}

export interface Program {
  name: string;
  language: "ladder";
  networks: Network[];
}

export interface Project {
  format: typeof kProjectFormat;
  name: string;
  board: string; // identifier of the board profile
  variables: Variable[];
  programs: Program[]; // run in this order at each scan
}

// The area of the board that an address names, or null.
export interface Address {
  area: "I" | "Q" | "IW" | "QW";
  index: number;
}

export function parseAddress(text: string): Address | null {
  const match = /^%(IW|QW|I|Q)(0|[1-9][0-9]{0,2})$/.exec(text);
  if (match === null) return null;
  const area = match[1] as Address["area"];
  const index = Number(match[2]);
  return index < (area.length === 2 ? kWords : kBits) ? { area, index } : null;
}

// An identifier of IEC 61131-3, which ignores the case of letters.
export function isName(text: string): boolean {
  return (
    text.length <= kMaxNameBytes &&
    /^[A-Za-z_][A-Za-z0-9_]*$/.test(text) &&
    !/^(true|false)$/i.test(text)
  );
}
