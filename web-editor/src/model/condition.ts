// The conditions of a GRAFCET, written as text (docs/project-format.md): the receptivity of
// a transition and the condition of an action. Only the form is read here: what a name
// stands for is judged by those who use the tree.
import { kMaxNameBytes, parseAddress } from "./project.ts";
import type { Comparison, Operand } from "./project.ts";

export const kMaxCondition = 200; // characters
export const kMaxNesting = 16; // of parentheses and NOT

const kMaxTime = 2147483647; // milliseconds

// A side of a comparison. duration: the constant was written as a time.
export interface Side {
  operand: Operand;
  duration?: boolean;
}

export type Expression =
  | { kind: "constant"; value: boolean }
  | { kind: "operand"; name: string }
  | { kind: "not"; of: Expression }
  | { kind: "and" | "or" | "xor"; items: Expression[] } // two at least
  | { kind: "rise" | "fall"; name: string }
  | { kind: "delay"; ms: number; step: number } // the step has been active for that long
  | { kind: "compare"; op: Comparison; left: Side; right: Side };

// at: the part of the text that cannot be read, "" for its end or its length.
export interface Fault {
  at: string;
}

export const isFault = (result: Expression | Fault): result is Fault => "at" in result;

// The name of a step: X and its number, with no zero before it.
export function stepOf(name: string): number | null {
  const match = /^[Xx](0|[1-9][0-9]{0,2})$/.exec(name);
  return match === null ? null : Number(match[1]);
}

const kUnits = { h: 3600000, min: 60000, m: 60000, s: 1000, ms: 1 };

// A time such as 2s, 1m30s or T#500ms in milliseconds, or null.
export function durationOf(text: string): number | null {
  const parts = /^(?:T#)?(.+)$/i.exec(text)![1]!;
  const part = "([0-9]+(?:\\.[0-9]+)?)";
  const form = new RegExp(
    `^(?:${part}h)?(?:${part}(?:min|m(?!s)))?(?:${part}s)?(?:${part}ms)?$`,
    "i",
  ).exec(parts);
  if (form === null) return null;
  const units = [kUnits.h, kUnits.m, kUnits.s, kUnits.ms];
  let total = 0;
  for (let i = 0; i < units.length; i++) {
    if (form[i + 1] !== undefined) total += Number(form[i + 1]) * units[i]!;
  }
  // Rounding takes away what the binary fractions add; half a millisecond stays refused.
  const whole = Math.round(total);
  return Math.abs(total - whole) < 1e-6 && whole <= kMaxTime ? whole : null;
}

// A word, a number, a time, a sign, or else any one character.
const kToken =
  /\s*([Tt]#[0-9A-Za-z_.]*|%?[A-Za-z_][A-Za-z0-9_.]*|-?[0-9][0-9A-Za-z_.]*|<>|<=|>=|[()/=<>]|\S)/y;

function tokensOf(text: string): string[] {
  const tokens: string[] = [];
  kToken.lastIndex = 0;
  for (let found = kToken.exec(text); found !== null; found = kToken.exec(text)) {
    tokens.push(found[1]!);
  }
  return tokens;
}

const kComparisons: readonly string[] = ["=", "<>", "<", "<=", ">", ">="];
const kKeywords = /^(and|or|xor|not)$/i;

const isNamePart = (text: string) =>
  text.length <= kMaxNameBytes && /^[A-Za-z_][A-Za-z0-9_]*$/.test(text);

// A variable, an address of the board or a pin of a block instance.
function isReference(token: string): boolean {
  if (token.startsWith("%")) return parseAddress(token) !== null;
  const parts = token.split(".");
  return parts.length <= 2 && parts.every(isNamePart) && !kKeywords.test(token);
}

class Reader {
  private readonly tokens: string[];
  private next = 0;
  private nesting = 0;

  constructor(tokens: string[]) {
    this.tokens = tokens;
  }

  // Throws a Fault.
  whole(): Expression {
    const found = this.or();
    if (this.next < this.tokens.length) this.fail(this.tokens[this.next]!);
    return found;
  }

  private fail(at: string): never {
    throw { at } satisfies Fault;
  }

  private peek(ahead = 0): string {
    return this.tokens[this.next + ahead] ?? "";
  }

  private take(): string {
    const token = this.peek();
    this.next++;
    return token;
  }

  private expect(wanted: string): void {
    const token = this.take();
    if (token !== wanted) this.fail(token);
  }

  private chain(kind: "and" | "or" | "xor", item: () => Expression): Expression {
    const items = [item()];
    while (this.peek().toLowerCase() === kind) {
      this.next++;
      items.push(item());
    }
    return items.length === 1 ? items[0]! : { kind, items };
  }

  private or(): Expression {
    const and = () => this.chain("and", () => this.unary());
    const xor = () => this.chain("xor", and);
    return this.chain("or", xor);
  }

  // Bounds what calls itself.
  private nested(token: string, inner: () => Expression): Expression {
    if (this.nesting === kMaxNesting) this.fail(token);
    this.nesting++;
    const found = inner();
    this.nesting--;
    return found;
  }

  private unary(): Expression {
    const token = this.peek();
    if (token.toLowerCase() === "not") {
      this.next++;
      return this.nested(token, () => ({ kind: "not", of: this.unary() }));
    }
    if (token === "(") {
      this.next++;
      return this.nested(token, () => {
        const inner = this.or();
        this.expect(")");
        return inner;
      });
    }
    const edge = token.toLowerCase();
    if ((edge === "re" || edge === "fe") && this.peek(1) === "(") {
      this.next += 2;
      const name = this.take();
      if (!isReference(name) || /^(true|false)$/i.test(name)) this.fail(name);
      this.expect(")");
      return { kind: edge === "re" ? "rise" : "fall", name };
    }
    return this.primary();
  }

  private primary(): Expression {
    const token = this.peek();
    const ms = durationOf(token || "?");
    if (ms !== null && this.peek(1) === "/") {
      this.next += 2;
      const name = this.take();
      const step = stepOf(name);
      if (step === null) this.fail(name);
      return { kind: "delay", ms, step };
    }
    const left = this.side();
    if (kComparisons.includes(this.peek())) {
      const op = this.take() as Comparison;
      return { kind: "compare", op, left, right: this.side() };
    }
    // Alone, a side is a boolean.
    const { operand } = left;
    if (typeof operand === "string") return { kind: "operand", name: operand };
    const bit = typeof operand === "boolean" || token === "1" || token === "0";
    if (!bit) this.fail(token);
    return { kind: "constant", value: Boolean(operand) };
  }

  private side(): Side {
    const token = this.take();
    if (/^(true|false)$/i.test(token)) return { operand: token.toLowerCase() === "true" };
    if (/^-?[0-9]+(\.[0-9]+)?$/.test(token)) {
      const value = Number(token);
      if (!Number.isFinite(value)) this.fail(token);
      return { operand: value };
    }
    const ms = token === "" ? null : durationOf(token);
    if (ms !== null) return { operand: ms, duration: true };
    if (!isReference(token)) this.fail(token);
    return { operand: token };
  }
}

export function parseCondition(text: string): Expression | Fault {
  if (text.length > kMaxCondition) return { at: "" };
  try {
    return new Reader(tokensOf(text)).whole();
  } catch (error) {
    if (typeof error === "object" && error !== null && "at" in error) return error as Fault;
    throw error;
  }
}

// The text of a condition with a name changed wherever it is read: that of a variable or a
// step ("name"), or of a block instance ("name.pin"). The rest is left as typed.
export function renameInCondition(
  text: string,
  from: string,
  to: string,
  instance: boolean,
): string {
  const wanted = from.toLowerCase();
  const whole = from.includes("."); // one pin of one instance, written "name.pin"
  kToken.lastIndex = 0;
  let result = "";
  let copied = 0;
  for (let found = kToken.exec(text); found !== null; found = kToken.exec(text)) {
    const token = found[1]!;
    const [name, pin] = (whole ? [token] : token.split(".")) as [string, string?];
    if (name.toLowerCase() !== wanted || (!whole && (pin !== undefined) !== instance)) {
      continue;
    }
    // A keyword is no name, nor is RE or FE before a parenthesis.
    const edge = /^(re|fe)$/i.test(token) && /^\s*\(/.test(text.slice(kToken.lastIndex));
    if (edge || kKeywords.test(token)) continue;
    const start = kToken.lastIndex - token.length;
    result += text.slice(copied, start) + (pin === undefined ? to : `${to}.${pin}`);
    copied = kToken.lastIndex;
  }
  return result + text.slice(copied);
}

// The names a condition reads as booleans and in comparisons, and the steps it times.
export interface Uses {
  booleans: string[];
  values: string[];
  steps: number[];
}

export function usesOf(tree: Expression): Uses {
  const uses: Uses = { booleans: [], values: [], steps: [] };
  const walk = (node: Expression) => {
    switch (node.kind) {
      case "operand":
      case "rise":
      case "fall":
        uses.booleans.push(node.name);
        break;
      case "not":
        walk(node.of);
        break;
      case "and":
      case "or":
      case "xor":
        node.items.forEach(walk);
        break;
      case "delay":
        uses.steps.push(node.step);
        break;
      case "compare":
        for (const { operand } of [node.left, node.right]) {
          if (typeof operand === "string") uses.values.push(operand);
        }
        break;
      case "constant":
        break;
    }
  };
  walk(tree);
  return uses;
}
