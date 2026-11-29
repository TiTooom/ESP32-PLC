// The source of a program: what the editor shows, saves and compiles
// (docs/project-format.md).

export const kProjectFormat = 1;

export const kMaxNameBytes = 47; // of the program format
export const kMaxVariables = 256; // each may become a symbol of the binary
export const kMaxPrograms = 32;
export const kMaxNetworks = 500; // in a project
export const kMaxElements = 4000; // in a project, with the parts and actions of charts
export const kMaxSteps = 128; // in a project
export const kMaxStepNumber = 999;
export const kMaxActions = 16; // of a step
export const kMaxBranches = 16; // of a choice or of sequences that run together
export const kMaxChartDepth = 8; // of branches, one within another
export const kMaxBoxes = 32; // code boxes in a project
export const kMaxBoxPins = 16; // inputs and outputs of a box
export const kMaxBoxValues = 32; // its pins and what it keeps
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

export interface LadderProgram {
  name: string;
  language: "ladder";
  networks: Network[];
}

// An action of a step. A continuous one holds its target true while the step is active and
// its condition holds; the others write it once, when the step becomes active or inactive.
export type Action =
  | { kind: "continuous"; target: string; when?: string }
  | { kind: "set" | "reset"; target: string; on: "activation" | "deactivation" }
  | CallAction;

// Runs a code box at each scan while the step is active, or once with `on`.
export interface CallAction {
  kind: "call";
  type: string; // the name of a box
  name: string; // of the instance
  pins: Record<string, Operand>;
  on?: "activation" | "deactivation";
}

export interface Step {
  kind: "step";
  number: number; // read by the program as X and this number
  initial?: boolean;
  actions?: Action[];
  comment?: string;
}

export interface Transition {
  kind: "transition";
  condition: string; // model/condition.ts
  comment?: string;
}

// One of the branches is taken: each begins with a transition.
export interface Choice {
  kind: "choice";
  branches: Part[][];
}

// All the branches run together: each begins and ends with a step.
export interface Simultaneous {
  kind: "parallel";
  branches: Part[][];
}

// Leads to a step, instead of the one that would come next.
export interface Jump {
  kind: "jump";
  step: number;
}

export type Part = Step | Transition | Choice | Simultaneous | Jump;

export interface GrafcetProgram {
  name: string;
  language: "grafcet";
  chart: Part[]; // from top to bottom
}

export type Program = LadderProgram | GrafcetProgram;

// The networks of a ladder program; a chart has none.
export const networksOf = (program: Program): Network[] =>
  program.language === "ladder" ? program.networks : [];

// "action": runs while it is activated. "function": inputs to outputs, with no memory.
// "block": keeps values from one scan to the next.
export type BoxKind = "action" | "function" | "block";

// A pin of a code box, or a value it keeps ("memory").
export interface BoxPin {
  name: string;
  type: VariableType;
  direction: "in" | "out" | "memory";
  initial?: boolean | number; // of a memory value; TIME in milliseconds
}

// Logic written in a language close to C (compiler/box_language.ts), used as a block.
// How many times a loop of a box may go back in one scan, unless the box says otherwise.
export const kLoopLimit = 100;
export const kMaxLoopLimit = 10000;

export interface CodeBox {
  name: string;
  kind: BoxKind;
  pins: BoxPin[];
  code: string;
  loopLimit?: number; // of its loops that are not written out
}

export interface Project {
  format: typeof kProjectFormat;
  name: string;
  board: string; // identifier of the board profile
  variables: Variable[];
  programs: Program[]; // run in this order at each scan
  boxes?: CodeBox[];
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
