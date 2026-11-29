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

// One name of a declaration, with the value it is given.
export type Declared = Place & { name: string; value: Expression | null };

// The values of a switch from one of its cases to the next one; label null: "default".
export type Section = Place & { label: Expression | null; body: Statement[] };

// Of the booleans only, in an assignment.
export type BitOp = "&" | "|" | "^";

export type Statement = Place &
  (
    | { kind: "declare"; type: BoxType; constant: boolean; names: Declared[] }
    // op: null for "=", else the operation made with the former value.
    | { kind: "assign"; name: string; op: BinaryOp | BitOp | null; value: Expression }
    | { kind: "switch"; value: Expression; sections: Section[] }
    | { kind: "break" }
    | { kind: "continue" }
    | { kind: "if"; test: Expression; yes: Statement[]; no: Statement[] }
    // test null: always true.
    | {
        kind: "for";
        init: Statement | null;
        test: Expression | null;
        step: Statement | null;
        body: Statement[];
      }
    // after: the test comes after the body, as in "do ... while".
    | { kind: "while"; test: Expression; body: Statement[]; after: boolean }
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

// "float" is another word for "real".
const kTypes: readonly string[] = ["bool", "int", "dint", "real", "float", "time"];
// Words of C that the language does not have.
const kUnsupported =
  /^(return|goto|void|struct|union|enum|typedef|sizeof|double|char|long|short|signed|unsigned|static)$/;
const kKeywords =
  /^(if|else|for|while|do|switch|case|default|break|continue|const|true|false|bool|int|dint|real|float|time)$/;
const typeNamed = (word: string) => (word === "float" ? "real" : word) as BoxType;

// True for a name that code may give to a pin or a local value.
export const isBoxName = (name: string) => {
  const word = name.toLowerCase(); // names ignore the case of letters
  const taken = /^(abs|min|max|limit)$/.test(word);
  return !kKeywords.test(word) && !kUnsupported.test(word) && !taken;
};

// Spaces and comments, then a word, a number with its units, a sign, or any character.
const kToken =
  /(?:\s|\/\/[^\n]*|\/\*[\s\S]*?\*\/)*(?:([A-Za-z_][A-Za-z0-9_]*)|((?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)[eE][-+][0-9]+[fF]?|(?:[0-9]|\.[0-9])[0-9A-Za-z_]*(?:\.[0-9A-Za-z_]*)*)|(\/\*)|(\|\||&&|==|!=|<=|>=|\+\+|--|\+=|-=|\*=|\/=|%=|&=|\|=|\^=|[-+*/%<>=!?:;,(){}])|(\S))?/y;

const kHex = /^0[xX][0-9A-Fa-f]+$/;
const kOctal = /^0[0-7]+$/;
// A number with a point or an exponent, which may end with an "f".
const kFraction =
  /^(?:(?:[0-9]+\.[0-9]*|\.[0-9]+)(?:[eE][-+]?[0-9]+)?|[0-9]+[eE][-+]?[0-9]+)[fF]?$/;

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
      const test = this.condition();
      const yes = this.body();
      const no = this.accept("else") ? this.body() : [];
      return { ...at, kind: "if", test, yes, no };
    }
    if (this.accept("for")) return this.loop(at);
    if (this.accept("while")) {
      const test = this.condition();
      return { ...at, kind: "while", test, body: this.body(), after: false };
    }
    if (this.accept("do")) {
      const body = this.body();
      this.expect("while");
      const test = this.condition();
      this.expect(";");
      return { ...at, kind: "while", test, body, after: true };
    }
    if (this.accept("switch")) return this.choice(at);
    if (token.text === "break" || token.text === "continue") {
      this.next++;
      this.expect(";");
      return { ...at, kind: token.text };
    }
    const constant = this.accept("const");
    if (constant || kTypes.includes(this.peek().text)) {
      return this.declaration(at, constant);
    }
    const found = this.simple(at);
    this.expect(";");
    return found;
  }

  private condition(): Expression {
    this.expect("(");
    const test = this.expression();
    this.expect(")");
    return test;
  }

  // int a, b = 2; after "const" if constant, which asks for each value.
  private declaration(at: Place, constant: boolean): Statement {
    const type = this.take();
    if (!kTypes.includes(type.text)) this.fail(type);
    const names: Declared[] = [];
    do {
      const token = this.name();
      // The first name is said where the declaration starts.
      const place = names.length === 0 ? at : { line: token.line, column: token.column };
      if (constant && this.peek().text !== "=") this.fail(this.peek());
      const value = this.accept("=") ? this.expression() : null;
      names.push({ ...place, name: token.text, value });
    } while (this.accept(","));
    this.expect(";");
    return { ...at, kind: "declare", type: typeNamed(type.text), constant, names };
  }

  private choice(at: Place): Statement {
    this.expect("(");
    const value = this.expression();
    this.expect(")");
    this.expect("{");
    return this.nested(() => {
      const sections: Section[] = [];
      while (!this.accept("}")) {
        const token = this.peek();
        const { line, column, text } = token;
        if (text === "case" || text === "default") {
          this.next++;
          const label = text === "case" ? this.expression() : null;
          this.expect(":");
          sections.push({ line, column, label, body: [] });
        } else {
          // Nothing runs before the first case.
          const held = sections.at(-1);
          if (held === undefined || token.kind === "end") this.fail(token);
          held.body.push(this.statement());
        }
      }
      return { ...at, kind: "switch", value, sections };
    });
  }

  // A change of a value.
  private simple(at: Place): Statement {
    const token = this.peek();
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
    const signs = ["=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^="];
    if (!signs.includes(sign.text)) this.fail(sign);
    const op = sign.text === "=" ? null : (sign.text[0] as BinaryOp | BitOp);
    return { ...at, kind: "assign", name, op, value: this.expression() };
  }

  // for (init; test; step), each part of which may be left out.
  private loop(at: Place): Statement {
    this.expect("(");
    const place = () => {
      const { line, column } = this.peek();
      return { line, column };
    };
    let init: Statement | null = null;
    if (!this.accept(";")) {
      const start = place();
      const constant = this.accept("const");
      if (constant || kTypes.includes(this.peek().text)) {
        init = this.declaration(start, constant);
      } else {
        init = this.simple(start);
        this.expect(";");
      }
    }
    const test = this.peek().text === ";" ? null : this.expression();
    this.expect(";");
    const step = this.peek().text === ")" ? null : this.simple(place());
    this.expect(")");
    return { ...at, kind: "for", init, test, step, body: this.body() };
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
      const to = typeNamed(this.tokens[this.next - 2]!.text);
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
      const fraction = kFraction.test(text);
      const octal = kOctal.test(text);
      // A whole number that starts with 0 is in base eight, as in C.
      if (fraction || octal || kHex.test(text) || /^(0|[1-9][0-9]*)$/.test(text)) {
        const value = octal
          ? Number.parseInt(text, 8)
          : Number(fraction ? text.replace(/[fF]$/, "") : text);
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
  for (let i = 0; i < tokens.length - 1; i++) {
    // A type in brackets is a cast, which declares nothing.
    if (!kTypes.includes(tokens[i]!.text.toLowerCase())) continue;
    for (let at = i + 1; at < tokens.length; at++) {
      const token = tokens[at]!;
      if (token.kind !== "name") break;
      if (token.text.toLowerCase() === wanted) return true;
      // To the next name of the same declaration, past the value of this one.
      let depth = 0;
      for (at++; at < tokens.length - 1; at++) {
        const { text } = tokens[at]!;
        if (depth === 0 && (text === "," || text === ";" || text === ")")) break;
        if (text === "(") depth++;
        else if (text === ")") depth--;
      }
      if (tokens[at]!.text !== ",") break;
    }
  }
  return false;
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
