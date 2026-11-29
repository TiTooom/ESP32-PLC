// The language of the code boxes, close to C (docs/code-boxes.md): its text read into a
// tree. Only the form is read here: types and names are judged when the code is written.
import { durationOf } from "../model/condition.ts";

export const kMaxCode = 4000; // characters
export const kMaxNest = 32; // of statements and expressions, one within another

export type BoxType = "bool" | "int" | "dint" | "real" | "time";

// Where something begins in the text, from 1.
export interface Place {
  line: number;
  column: number;
}

export type Expression = Place &
  (
    | { kind: "number"; value: number; fraction: boolean }
    | { kind: "time"; ms: number }
    | { kind: "bool"; value: boolean }
    | { kind: "name"; name: string }
    | { kind: "unary"; op: "!" | "-" | "+"; of: Expression }
    | { kind: "cast"; to: BoxType; of: Expression }
    | { kind: "binary"; op: BinaryOp; left: Expression; right: Expression }
    | { kind: "choose"; test: Expression; yes: Expression; no: Expression }
    | { kind: "call"; name: string; args: Expression[] }
  );

export type BinaryOp =
  | "||"
  | "&&"
  | "=="
  | "!="
  | "<"
  | "<="
  | ">"
  | ">="
  | "+"
  | "-"
  | "*"
  | "/"
  | "%";

export type Statement = Place &
  (
    | { kind: "declare"; type: BoxType; name: string; value: Expression | null }
    // op: null for "=", else the operation made with the former value.
    | { kind: "assign"; name: string; op: BinaryOp | null; value: Expression }
    | { kind: "if"; test: Expression; yes: Statement[]; no: Statement[] }
    | {
        kind: "for";
        type: "int" | "dint";
        name: string;
        from: Expression;
        compare: "<" | "<=" | ">" | ">=";
        limit: Expression;
        step: Expression; // added to the variable
        negated: boolean; // the step is taken away instead
        body: Statement[];
      }
    | { kind: "block"; body: Statement[] }
  );

// The first thing of the text that cannot be read.
export interface SyntaxFault extends Place {
  code: "badSyntax" | "notSupported" | "tooDeep" | "tooMany";
  found: string; // "" at the end of the text
}

export const isSyntaxFault = (result: Statement[] | SyntaxFault): result is SyntaxFault =>
  !Array.isArray(result);

interface Token extends Place {
  text: string;
  kind: "name" | "number" | "sign" | "end" | "bad";
}

const kTypes: readonly string[] = ["bool", "int", "dint", "real", "time"];
// Words of C that the language does not have.
const kUnsupported = /^(while|do|return|break|continue|switch|case|goto|void|struct|float|double|char|long|short|unsigned|static|const)$/;
const kKeywords = /^(if|else|for|true|false|bool|int|dint|real|time)$/;

// True for a name that code may give to a pin or a local value.
export const isBoxName = (name: string) => {
  const word = name.toLowerCase(); // names ignore the case of letters
  const taken = /^(abs|min|max|limit)$/.test(word);
  return !kKeywords.test(word) && !kUnsupported.test(word) && !taken;
};

// Spaces and comments, then a word, a number with its units, a sign, or any character.
const kToken =
  /(?:\s|\/\/[^\n]*|\/\*[\s\S]*?\*\/)*(?:([A-Za-z_][A-Za-z0-9_]*)|([0-9][0-9A-Za-z_]*(?:\.[0-9A-Za-z_]*)*)|(\/\*)|(\|\||&&|==|!=|<=|>=|\+\+|--|\+=|-=|\*=|\/=|%=|[-+*/%<>=!?:;,(){}])|(\S))?/y;

function tokensOf(text: string): Token[] {
  const tokens: Token[] = [];
  let line = 1;
  let start = 0; // of the line
  let counted = 0; // characters whose line breaks are counted
  const placeOf = (index: number): Place => {
    for (; counted < index; counted++) {
      if (text[counted] === "\n") {
        line++;
        start = counted + 1;
      }
    }
    return { line, column: index - start + 1 };
  };
  kToken.lastIndex = 0;
  for (;;) {
    const found = kToken.exec(text)!;
    const [, name, number, unclosed, sign, other] = found;
    const word = name ?? number ?? sign ?? unclosed ?? other;
    if (word === undefined) break;
    const kind =
      name !== undefined
        ? "name"
        : number !== undefined
          ? "number"
          : sign !== undefined
            ? "sign"
            : "bad";
    tokens.push({ text: word, kind, ...placeOf(kToken.lastIndex - word.length) });
    if (unclosed !== undefined) break; // the rest is a comment without an end
  }
  tokens.push({ text: "", kind: "end", ...placeOf(text.length) });
  return tokens;
}

// From the loosest to the tightest.
const kLevels: BinaryOp[][] = [
  ["||"],
  ["&&"],
  ["==", "!="],
  ["<", "<=", ">", ">="],
  ["+", "-"],
  ["*", "/", "%"],
];

class Reader {
  private readonly tokens: Token[];
  private next = 0;
  private depth = 0;

  constructor(tokens: Token[]) {
    this.tokens = tokens;
  }

  // Throws a SyntaxFault.
  program(): Statement[] {
    const found: Statement[] = [];
    while (this.peek().kind !== "end") found.push(this.statement());
    return found;
  }

  private fail(token: Token, code: SyntaxFault["code"] = "badSyntax"): never {
    const { line, column, text } = token;
    throw { code, line, column, found: text.slice(0, 32) } satisfies SyntaxFault;
  }

  private peek(ahead = 0): Token {
    return this.tokens[Math.min(this.next + ahead, this.tokens.length - 1)]!;
  }

  private take(): Token {
    const token = this.peek();
    this.next++;
    return token;
  }

  private accept(text: string): boolean {
    if (this.peek().text !== text) return false;
    this.next++;
    return true;
  }

  private expect(text: string): Token {
    const token = this.take();
    if (token.text !== text) this.fail(token);
    return token;
  }

  // A name that code may define or read.
  private name(): Token {
    const token = this.take();
    if (kUnsupported.test(token.text.toLowerCase())) this.fail(token, "notSupported");
    if (token.kind !== "name" || !isBoxName(token.text)) this.fail(token);
    return token;
  }

  // Bounds what calls itself.
  private nested<T>(inner: () => T): T {
    if (this.depth === kMaxNest) this.fail(this.peek(), "tooDeep");
    this.depth++;
    const found = inner();
    this.depth--;
    return found;
  }

  private body(): Statement[] {
    return this.nested(() => {
      const one = this.statement();
      return one.kind === "block" ? one.body : [one];
    });
  }

  private statement(): Statement {
    const token = this.peek();
    const { line, column } = token;
    const at = { line, column };
    if (this.accept("{")) {
      return this.nested(() => {
        const body: Statement[] = [];
        while (!this.accept("}")) {
          if (this.peek().kind === "end") this.fail(this.peek());
          body.push(this.statement());
        }
        return { ...at, kind: "block", body };
      });
    }
    if (this.accept(";")) return { ...at, kind: "block", body: [] };
    if (this.accept("if")) {
      this.expect("(");
      const test = this.expression();
      this.expect(")");
      const yes = this.body();
      const no = this.accept("else") ? this.body() : [];
      return { ...at, kind: "if", test, yes, no };
    }
    if (this.accept("for")) return this.loop(at);
    const found = this.simple(at);
    this.expect(";");
    return found;
  }

  // A declaration or a change of a value.
  private simple(at: Place): Statement {
    const token = this.peek();
    if (kTypes.includes(token.text)) {
      this.next++;
      const name = this.name().text;
      const value = this.accept("=") ? this.expression() : null;
      return { ...at, kind: "declare", type: token.text as BoxType, name, value };
    }
    const one: Expression = { ...at, kind: "number", value: 1, fraction: false };
    if (token.text === "++" || token.text === "--") {
      this.next++;
      const name = this.name().text;
      return { ...at, kind: "assign", name, op: token.text === "++" ? "+" : "-", value: one };
    }
    const name = this.name().text;
    const sign = this.take();
    if (sign.text === "++" || sign.text === "--") {
      return { ...at, kind: "assign", name, op: sign.text === "++" ? "+" : "-", value: one };
    }
    if (!["=", "+=", "-=", "*=", "/=", "%="].includes(sign.text)) this.fail(sign);
    const op = sign.text === "=" ? null : (sign.text[0] as BinaryOp);
    return { ...at, kind: "assign", name, op, value: this.expression() };
  }

  // for (int i = a; i < b; i++): the only form of loop.
  private loop(at: Place): Statement {
    this.expect("(");
    const type = this.take();
    if (type.text !== "int" && type.text !== "dint") this.fail(type);
    const name = this.name().text;
    this.expect("=");
    const from = this.expression();
    this.expect(";");
    const same = () => {
      const token = this.take();
      if (token.text !== name) this.fail(token);
    };
    same();
    const compare = this.take();
    if (!["<", "<=", ">", ">="].includes(compare.text)) this.fail(compare);
    const limit = this.expression();
    this.expect(";");
    const prefix = this.peek().text === "++" || this.peek().text === "--";
    const first = prefix ? this.take() : null;
    same();
    const sign = first ?? this.take();
    let step: Expression = { ...at, kind: "number", value: 1, fraction: false };
    if (sign.text === "+=" || sign.text === "-=") step = this.expression();
    else if (sign.text !== "++" && sign.text !== "--") this.fail(sign);
    this.expect(")");
    return {
      ...at,
      kind: "for",
      type: type.text as "int" | "dint",
      name,
      from,
      compare: compare.text as "<" | "<=" | ">" | ">=",
      limit,
      step,
      negated: sign.text === "--" || sign.text === "-=",
      body: this.body(),
    };
  }

  private expression(): Expression {
    return this.nested(() => {
      const test = this.level(0);
      if (!this.accept("?")) return test;
      const yes = this.expression();
      this.expect(":");
      const no = this.expression();
      const { line, column } = test;
      return { line, column, kind: "choose", test, yes, no };
    });
  }

  private level(index: number): Expression {
    if (index === kLevels.length) return this.unary();
    let left = this.level(index + 1);
    // A chain builds a tree as deep as it is long: bounded as nesting is.
    for (let length = 0; kLevels[index]!.includes(this.peek().text as BinaryOp); length++) {
      if (length === kMaxNest) this.fail(this.peek(), "tooDeep");
      const op = this.take().text as BinaryOp;
      const right = this.level(index + 1);
      const { line, column } = left;
      left = { line, column, kind: "binary", op, left, right };
    }
    return left;
  }

  private unary(): Expression {
    const token = this.peek();
    const { line, column } = token;
    if (token.text === "!" || token.text === "-" || token.text === "+") {
      this.next++;
      return this.nested(() => ({
        line,
        column,
        kind: "unary",
        op: token.text as "!" | "-" | "+",
        of: this.unary(),
      }));
    }
    if (token.text === "(" && kTypes.includes(this.peek(1).text) && this.peek(2).text === ")") {
      this.next += 3;
      const to = this.tokens[this.next - 2]!.text as BoxType;
      return this.nested(() => ({ line, column, kind: "cast", to, of: this.unary() }));
    }
    return this.primary();
  }

  private primary(): Expression {
    const token = this.take();
    const { line, column, text } = token;
    const at = { line, column };
    if (text === "(") {
      const inner = this.expression();
      this.expect(")");
      return inner;
    }
    if (text === "true" || text === "false") {
      return { ...at, kind: "bool", value: text === "true" };
    }
    if (token.kind === "number") {
      if (/^[0-9]+(\.[0-9]+)?$/.test(text)) {
        const value = Number(text);
        const fraction = text.includes(".");
        const held = fraction
          ? Number.isFinite(Math.fround(value))
          : value <= 2147483647;
        if (!held) this.fail(token);
        return { ...at, kind: "number", value, fraction };
      }
      const ms = durationOf(text);
      if (ms === null) this.fail(token);
      return { ...at, kind: "time", ms };
    }
    if (token.kind !== "name") this.fail(token);
    if (this.accept("(")) {
      const args: Expression[] = [];
      while (!this.accept(")")) {
        if (args.length > 0) this.expect(",");
        if (args.length === 3) this.fail(this.peek());
        args.push(this.expression());
      }
      return { ...at, kind: "call", name: text, args };
    }
    if (kUnsupported.test(text)) this.fail(token, "notSupported");
    if (!isBoxName(text)) this.fail(token);
    return { ...at, kind: "name", name: text };
  }
}

// The code with a name changed wherever it is read or written; comments are left alone.
export function renameInCode(code: string, from: string, to: string): string {
  const wanted = from.toLowerCase();
  let result = "";
  let copied = 0;
  kToken.lastIndex = 0;
  for (;;) {
    const found = kToken.exec(code)!;
    const [, name, , unclosed] = found;
    if (found[0].trim() === "" || unclosed !== undefined) break;
    if (name !== undefined && name.toLowerCase() === wanted) {
      result += code.slice(copied, kToken.lastIndex - name.length) + to;
      copied = kToken.lastIndex;
    }
    // Nothing but spaces and comments is left.
    if (found.slice(1).every((part) => part === undefined)) break;
  }
  return result + code.slice(copied);
}

// True if the code declares a local value of this name, even where it cannot be read.
export function declaresLocal(code: string, name: string): boolean {
  const wanted = name.toLowerCase();
  const tokens = tokensOf(code);
  return tokens.some(
    (token, i) =>
      i > 0 &&
      token.text.toLowerCase() === wanted &&
      kTypes.includes(tokens[i - 1]!.text.toLowerCase()),
  );
}

export function readCode(text: string): Statement[] | SyntaxFault {
  if (text.length > kMaxCode) return { code: "tooMany", line: 1, column: 1, found: "" };
  try {
    return new Reader(tokensOf(text)).program();
  } catch (error) {
    if (typeof error === "object" && error !== null && "found" in error) {
      return error as SyntaxFault;
    }
    throw error;
  }
}
