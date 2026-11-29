// The instructions of the code of a box, with the judgement of its names and types.
//
// Whole numbers are worked out on 32 bits and bounded when stored in an int. A loop with
// constant bounds is written out turn by turn; any other one goes back with a LOOP, which
// the engine counts: past the limit of the box, the program stops in fault.
import type { ErrorCode } from "../model/project_check.ts";
import { Assembler } from "./assembler.ts";
import { Area, Op, kLimits } from "./binary.ts";
import type {
  BoxType,
  Declared,
  Expression,
  Place,
  Statement,
} from "./box_language.ts";

export const kMaxTurns = 1000; // of one loop

export type Direction = "in" | "out" | "memory";

// A pin of a box, in the cell that one instance gives it.
export interface Held {
  type: BoxType;
  direction: Direction;
  cell: number;
}

export interface BoxContext {
  out: Assembler;
  pins: ReadonlyMap<string, Held>; // by name in lower case
  allocate(): number; // a data cell for a local value
  report(code: ErrorCode, at: Place, detail?: string): void;
  // Counts one turn or one statement: false once the compilation has done enough, so that
  // no code keeps it busy for ever, written or not.
  work(): boolean;
  limit: number; // how many times a loop may go back in one scan
  counter(): number | null; // that of a new loop, or null once there are no more
  judging?: boolean; // only to find errors: each loop body is read once
}

// The type of a value; a constant written has none of its own until it is used.
type Kind = BoxType | "integer" | "fraction";

interface Value {
  kind: Kind;
  constant?: number; // known while compiling
  push(as: BoxType): void; // puts it on the stack, under the form of a type
}

interface Name {
  type: BoxType;
  cell?: number;
  writable: boolean;
  constant?: number; // known while compiling: a constant, or the variable of a loop
}

// The jumps out of a loop or a switch, to be landed once it is written.
interface Exit {
  breaks: number[];
  continues: number[] | null; // null: a switch, which "continue" goes through
}

interface Counted {
  type: "int" | "dint";
  name: string;
  from: number;
  compare: "<" | "<=" | ">" | ">=";
  limit: number;
  delta: number; // added to the variable at each turn
}

// True if an expression reads a name that `wanted` accepts.
function reads(expression: Expression, wanted: (name: string) => boolean): boolean {
  switch (expression.kind) {
    case "name":
      return wanted(expression.name);
    case "unary":
    case "cast":
      return reads(expression.of, wanted);
    case "binary":
      return reads(expression.left, wanted) || reads(expression.right, wanted);
    case "choose":
      return [expression.test, expression.yes, expression.no].some((part) =>
        reads(part, wanted),
      );
    case "call":
      return expression.args.some((part) => reads(part, wanted));
    default:
      return false;
  }
}

// True if statements change a name that `wanted` accepts.
function writes(statements: Statement[], wanted: (name: string) => boolean): boolean {
  return statements.some((statement) => {
    switch (statement.kind) {
      case "assign":
        return wanted(statement.name);
      case "if":
        return writes(statement.yes, wanted) || writes(statement.no, wanted);
      case "block":
      case "while":
        return writes(statement.body, wanted);
      case "switch":
        return statement.sections.some((section) => writes(section.body, wanted));
      case "for": {
        const { init, step, body } = statement;
        const around = [init, step].filter((part) => part !== null);
        return writes([...around, ...body], wanted);
      }
      default:
        return false;
    }
  });
}

const isWhole = (kind: Kind) => kind === "int" || kind === "dint" || kind === "integer";
const isReal = (kind: Kind) => kind === "real" || kind === "fraction";
const isNumber = (kind: Kind) => isWhole(kind) || isReal(kind);

const realBits = (value: number) => new Int32Array(new Float32Array([value]).buffer)[0]!;
const fitsInt = (value: number) => value >= -32768 && value <= 32767;
const fitsDint = (value: number) => value >= -2147483648 && value <= 2147483647;

// The type in which values meet, or null if they cannot.
function meet(...values: Value[]): BoxType | null {
  const kinds = values.map((value) => value.kind);
  if (kinds.includes("bool")) return kinds.every((kind) => kind === "bool") ? "bool" : null;
  if (kinds.includes("time")) {
    // A whole constant is a time in milliseconds.
    return kinds.every((kind) => kind === "time" || kind === "integer") ? "time" : null;
  }
  if (kinds.some(isReal)) return "real";
  const narrow = (value: Value) =>
    value.kind === "int" || (value.kind === "integer" && fitsInt(value.constant!));
  return values.every(narrow) ? "int" : "dint";
}

// True if a value may be stored in something of this type without a cast.
function assignable(type: BoxType, value: Value): boolean {
  const { kind, constant } = value;
  switch (type) {
    case "bool":
      return kind === "bool";
    case "int":
      return kind === "int" || (kind === "integer" && fitsInt(constant!));
    case "dint":
      return isWhole(kind);
    case "real":
      return isNumber(kind);
    case "time":
      return kind === "time" || (kind === "integer" && constant! >= 0);
  }
}

// A whole operation on two constants, as the engine makes it.
function folded(op: string, a: number, b: number): number {
  switch (op) {
    case "+":
      return (a + b) | 0;
    case "-":
      return (a - b) | 0;
    case "*":
      return Math.imul(a, b);
    case "/":
      return Math.trunc(a / b) | 0;
    default:
      return (a % b) | 0;
  }
}

const kWholeOps: Record<string, number> = {
  "+": Op.add, "-": Op.sub, "*": Op.mul, "/": Op.div, "%": Op.mod,
  "==": Op.eq, "!=": Op.ne, "<": Op.lt, "<=": Op.le, ">": Op.gt, ">=": Op.ge,
  min: Op.min, max: Op.max, abs: Op.abs,
};
const kRealOps: Record<string, number> = {
  "+": Op.fadd, "-": Op.fsub, "*": Op.fmul, "/": Op.fdiv,
  "==": Op.feq, "!=": Op.fne, "<": Op.flt, "<=": Op.fle, ">": Op.fgt, ">=": Op.fge,
  min: Op.fmin, max: Op.fmax, abs: Op.fabs,
};

class Writer {
  private out: Assembler;
  private readonly context: BoxContext;
  private readonly scopes: Map<string, Name>[] = [new Map()];
  // The cell of each declaration, and of the value of each switch.
  private readonly cells = new Map<Declared | Statement, number>();
  private exits: Exit[] = []; // of the loops and switches around what is written
  private full = false;
  private deep = false; // the stack has been said to be passed
  private judging: boolean;

  constructor(context: BoxContext) {
    this.context = context;
    this.out = context.out;
    this.judging = context.judging === true;
    for (const [name, { type, direction, cell }] of context.pins) {
      this.scopes[0]!.set(name, { type, cell, writable: direction !== "in" });
    }
  }

  // Writes statements one after the other. True if the run never goes past them.
  body(statements: Statement[]): boolean {
    this.scopes.push(new Map());
    let left = false;
    for (const statement of statements) {
      if (!this.spend(statement)) break;
      // What follows a break or a continue is only judged: the engine refuses code that
      // nothing reaches.
      if (left) this.aside(() => this.statement(statement));
      else left = this.statement(statement);
      if (!this.deep && this.out.peak() > kLimits.stackDepth) {
        this.deep = true;
        this.context.report("tooComplex", statement);
      }
      // One instruction is kept for the end.
      if (this.out.code.length >= kLimits.instructions) this.stop(statement);
    }
    this.scopes.pop();
    return left;
  }

  // Judges code that is not part of the program: written into code that is thrown away.
  private aside(write: () => void): void {
    const kept = { out: this.out, judging: this.judging, exits: this.exits };
    this.out = new Assembler();
    this.judging = true;
    this.exits = kept.exits.map(({ continues }) => ({
      breaks: [],
      continues: continues && [],
    }));
    write();
    ({ out: this.out, judging: this.judging, exits: this.exits } = kept);
  }

  // The cell kept for a part of the tree, the same one each time it is written.
  private cellOf(part: Declared | Statement): number {
    let cell = this.cells.get(part);
    if (cell === undefined) {
      cell = this.context.allocate();
      this.cells.set(part, cell);
    }
    return cell;
  }

  private stop(at: Place): void {
    if (this.full) return;
    this.full = true;
    this.context.report("tooLarge", at);
  }

  // False once nothing more is to be written.
  private spend(at: Place): boolean {
    if (!this.full && !this.context.work()) this.stop(at);
    return !this.full;
  }

  private find(name: string): Name | undefined {
    const key = name.toLowerCase();
    for (let i = this.scopes.length - 1; i >= 0; i--) {
      const found = this.scopes[i]!.get(key);
      if (found !== undefined) return found;
    }
    return undefined;
  }

  private define(name: string, what: Name, at: Place): void {
    if (this.find(name) !== undefined) this.context.report("duplicateName", at, name);
    this.scopes.at(-1)!.set(name.toLowerCase(), what);
  }

  private store(cell: number): void {
    this.out.emit(Op.store, -1, Area.d, cell);
  }

  private declaration(type: BoxType, constant: boolean, declared: Declared): void {
    const { name, value: written } = declared;
    // The value is read before the name exists.
    const value = written === null ? null : this.value(written);
    const fits = value === null || assignable(type, value);
    if (!fits) this.context.report("typeMismatch", declared, name);
    const what: Name = { type, writable: !constant };
    if (constant && fits && value?.constant !== undefined) {
      // A constant known while compiling takes no cell.
      what.constant = value.constant;
    } else {
      what.cell = this.cellOf(declared);
      if (written === null) {
        this.out.push(0);
        this.store(what.cell);
      } else if (value !== null && fits) {
        this.put(value, type);
        this.store(what.cell);
      }
    }
    this.define(name, what, declared);
  }

  // True if the run never goes past this statement.
  private statement(statement: Statement): boolean {
    const { report } = this.context;
    switch (statement.kind) {
      case "declare":
        for (const declared of statement.names) {
          this.declaration(statement.type, statement.constant, declared);
        }
        return false;
      case "assign": {
        const target = this.find(statement.name);
        let value = this.value(statement.value);
        if (target === undefined) {
          report("unknownName", statement, statement.name);
          return false;
        }
        if (!target.writable) {
          report("notWritable", statement, statement.name);
          return false;
        }
        const { op } = statement;
        if (value !== null && op !== null) {
          value =
            op === "&" || op === "|" || op === "^"
              ? this.bits(op, this.read(target), value, statement)
              : this.binary(op, this.read(target), value, statement);
        }
        if (value === null) return false;
        if (!assignable(target.type, value)) {
          report("typeMismatch", statement, statement.name);
          return false;
        }
        this.put(value, target.type);
        this.store(target.cell!);
        return false;
      }
      case "if": {
        this.boolean(statement.test);
        const skip = this.out.jump(Op.jz, -1);
        const yes = this.body(statement.yes);
        if (statement.no.length === 0) {
          this.out.land(skip);
          return false;
        }
        const end = yes ? null : this.out.jump(Op.jmp, 0);
        this.out.land(skip);
        const no = this.body(statement.no);
        if (end !== null) this.out.land(end);
        return yes && no;
      }
      case "switch":
        return this.select(statement);
      case "break":
      case "continue": {
        const exit = [...this.exits].reverse().find(
          (held) => statement.kind === "break" || held.continues !== null,
        );
        if (exit === undefined) {
          report("badBreak", statement, statement.kind);
          return false;
        }
        const jumps = statement.kind === "break" ? exit.breaks : exit.continues!;
        jumps.push(this.out.jump(Op.jmp, 0));
        return true;
      }
      case "for":
        return this.loop(statement);
      case "while":
        return statement.after
          ? this.repeat(statement, null, statement.body, null, statement.test)
          : this.repeat(statement, statement.test, statement.body, null, null);
      case "block":
        return this.body(statement.body);
    }
  }

  // The value is held in a cell, compared with each case in turn; the sections follow one
  // another, so that one without a break goes on into the next.
  private select(statement: Statement & { kind: "switch" }): boolean {
    const { report } = this.context;
    const value = this.value(statement.value);
    if (value !== null && !isWhole(value.kind)) {
      report("typeMismatch", statement.value, "switch");
    }
    const cell = this.cellOf(statement);
    if (value !== null && isWhole(value.kind)) {
      value.push("dint");
      this.store(cell);
    }
    const labels = new Set<number>();
    let others = false; // a default was met
    const enter = statement.sections.map((section) => {
      if (section.label === null) {
        if (others) report("badSwitch", section);
        others = true;
        return null;
      }
      const label = this.value(section.label);
      if (label === null) return null;
      const { constant, kind } = label;
      if (!isWhole(kind) || constant === undefined || labels.has(constant)) {
        report("badSwitch", section.label);
        return null;
      }
      labels.add(constant);
      this.out.emit(Op.load, 1, Area.d, cell);
      this.out.push(constant);
      this.out.emit(Op.ne, -1);
      return this.out.jump(Op.jz, -1); // taken when equal
    });
    // Taken when no case is equal.
    const otherwise = this.out.jump(Op.jmp, 0);
    const exit: Exit = { breaks: [], continues: null };
    // "continue" goes through the switch, to the loop around it.
    this.exits.push(exit);
    let left = true;
    statement.sections.forEach((section, i) => {
      const jump = section.label === null ? otherwise : enter[i]!;
      if (jump !== null) this.out.land(jump);
      left = this.body(section.body);
    });
    this.exits.pop();
    if (!others) this.out.land(otherwise);
    exit.breaks.forEach((jump) => this.out.land(jump));
    return others && left && exit.breaks.length === 0;
  }

  private loop(statement: Statement & { kind: "for" }): boolean {
    this.scopes.push(new Map());
    const counted = this.counted(statement);
    let left = false;
    if (counted === null) {
      const { init, test, body, step } = statement;
      if (init !== null) this.statement(init);
      left = this.repeat(statement, test, body, step, null);
    } else {
      left = this.unroll(statement, counted);
    }
    this.scopes.pop();
    return left;
  }

  // A loop that goes back as the program runs: the test before the body (while, for) or
  // after it (do). "continue" goes to the step, or to the test that follows.
  private repeat(
    at: Statement,
    before: Expression | null,
    body: Statement[],
    step: Statement | null,
    after: Expression | null,
  ): boolean {
    const top = this.out.code.length;
    // A test that is left out is always true; its jump keeps the end of the loop reached.
    let out: number | null = null;
    const leaveUnless = (test: Expression | null) => {
      if (test === null) this.out.push(1);
      else this.boolean(test);
      out = this.out.jump(Op.jz, -1);
    };
    if (after === null) leaveUnless(before);
    const exit: Exit = { breaks: [], continues: [] };
    this.exits.push(exit);
    const left = this.body(body);
    this.exits.pop();
    exit.continues!.forEach((jump) => this.out.land(jump));
    const end = () => {
      if (step !== null) this.statement(step);
      if (after !== null) leaveUnless(after);
      this.back(at, top);
    };
    // What nothing reaches is only judged.
    if (left && exit.continues!.length === 0) {
      // Where a jump written aside stands is no place of the program.
      const kept = out;
      this.aside(end);
      out = kept;
    } else end();
    if (out !== null) this.out.land(out);
    exit.breaks.forEach((jump) => this.out.land(jump));
    // A do whose body always leaves it has no test to leave by, only its breaks.
    return false;
  }

  private back(at: Place, top: number): void {
    if (this.judging) return;
    const counter = this.context.counter();
    if (counter === null) this.context.report("tooMany", at, "loops");
    else this.out.back(top, counter, this.context.limit);
  }

  // The parts of a loop written as "for (int i = a; i < b; i++)", with constants, that its
  // body leaves alone; null for any other loop.
  private counted(statement: Statement & { kind: "for" }): Counted | null {
    const { init, test, step, body } = statement;
    if (init?.kind !== "declare" || init.constant || init.names.length !== 1) return null;
    const { type, names } = init;
    const [{ name, value }] = names as [Declared];
    if ((type !== "int" && type !== "dint") || value === null) return null;
    const same = (other: string) => other.toLowerCase() === name.toLowerCase();
    if (test?.kind !== "binary" || !["<", "<=", ">", ">="].includes(test.op)) return null;
    if (test.left.kind !== "name" || !same(test.left.name)) return null;
    if (step?.kind !== "assign" || !same(step.name)) return null;
    if (step.op !== "+" && step.op !== "-") return null;
    const bounds = [value, test.right, step.value];
    if (bounds.some((bound) => reads(bound, same)) || writes(body, same)) return null;
    const [from, limit, by] = bounds.map((bound) => {
      const found = this.value(bound);
      return found !== null && isWhole(found.kind) ? found.constant : undefined;
    });
    if (from === undefined || limit === undefined || by === undefined) return null;
    const compare = test.op as Counted["compare"];
    return { type, name, from, compare, limit, delta: step.op === "-" ? -by : by };
  }

  // Writes a counted loop turn by turn.
  private unroll(statement: Statement & { kind: "for" }, counted: Counted): boolean {
    const { report } = this.context;
    const { type, name, from, compare, limit, delta } = counted;
    const breaks: number[] = [];
    // True if nothing goes on to the next turn.
    const turn = (value: number): boolean => {
      const exit: Exit = { breaks, continues: [] };
      this.exits.push(exit);
      this.scopes.push(new Map());
      this.define(name, { type, constant: value, writable: false }, statement.init!);
      const left = this.body(statement.body);
      this.scopes.pop();
      this.exits.pop();
      exit.continues!.forEach((jump) => this.out.land(jump));
      return left && exit.continues!.length === 0;
    };
    // Where the run goes once the loop is over; false: it always goes there.
    const over = (left: boolean) => {
      const reached = breaks.length > 0;
      breaks.forEach((jump) => this.out.land(jump));
      return left && !reached;
    };
    // The body of a loop never run, or refused, is read once for its errors.
    const judge = () => {
      this.aside(() => turn(from));
      breaks.length = 0; // their places are not those of the program
      return false;
    };
    const upwards = compare.startsWith("<");
    const goes = (i: number) =>
      compare === "<" ? i < limit : compare === "<=" ? i <= limit : compare === ">" ? i > limit : i >= limit;
    // Towards the limit, or the loop would never end.
    if (delta === 0 || delta > 0 !== upwards) {
      report("badLoop", statement);
      return judge();
    }
    const turns: number[] = [];
    for (let i = from; goes(i) && turns.length <= kMaxTurns; i += delta) turns.push(i);
    const fits = type === "int" ? fitsInt : fitsDint;
    // The value after the last turn must be held too.
    const after = turns.length === 0 ? from : turns.at(-1)! + delta;
    if (turns.length > kMaxTurns || !fits(from) || !fits(after)) {
      report("badLoop", statement);
      return judge();
    }
    if (turns.length === 0) return judge();
    if (this.judging) return over(turn(from));
    let left = false;
    for (const value of turns) {
      if (!this.spend(statement)) break;
      left = turn(value);
      // The turns that nothing reaches are not written.
      if (left) break;
    }
    return over(left);
  }

  // &=, |= and ^= of booleans: both sides are worked out, as in C.
  private bits(op: "&" | "|" | "^", left: Value, right: Value, at: Place): Value | null {
    if (left.kind !== "bool" || right.kind !== "bool") {
      this.context.report("typeMismatch", at, `${op}=`);
      return null;
    }
    return this.computed("bool", () => {
      left.push("bool");
      right.push("bool");
      this.out.emit(op === "&" ? Op.and : op === "|" ? Op.or : Op.xor, -1);
    });
  }

  // A value pushed to be stored: bounded if the place is narrow.
  private put(value: Value, type: BoxType): void {
    value.push(type);
    const held = value.constant !== undefined && fitsInt(value.constant);
    if (type === "int" && !held) this.out.emit(Op.itoint, 0);
  }

  private boolean(written: Expression): void {
    const value = this.value(written);
    if (value !== null && value.kind === "bool") value.push("bool");
    else {
      if (value !== null) this.context.report("notBoolean", written);
      this.out.push(0);
    }
  }

  private constant(kind: Kind, constant: number): Value {
    return {
      kind,
      constant,
      push: (as) => this.out.push(as === "real" ? realBits(constant) : constant | 0),
    };
  }

  // A value that code computes: whole numbers become REAL ones when asked.
  private computed(kind: BoxType, write: () => void): Value {
    return {
      kind,
      push: (as) => {
        write();
        if (as === "real" && kind !== "real") this.out.emit(Op.itof, 0);
      },
    };
  }

  private read(name: Name): Value {
    if (name.constant !== undefined) {
      const { constant, type } = name;
      return { ...this.constant(type, constant) };
    }
    return this.computed(name.type, () => this.out.emit(Op.load, 1, Area.d, name.cell!));
  }

  // Null once an error is reported.
  private value(written: Expression): Value | null {
    const { report } = this.context;
    switch (written.kind) {
      case "number": {
        const { value, fraction } = written;
        return this.constant(fraction ? "fraction" : "integer", value);
      }
      case "time":
        return this.constant("time", written.ms);
      case "bool":
        return this.constant("bool", Number(written.value));
      case "name": {
        const found = this.find(written.name);
        if (found !== undefined) return this.read(found);
        report("unknownName", written, written.name);
        return null;
      }
      case "unary":
        return this.unary(written);
      case "cast": {
        const value = this.value(written.of);
        return value === null ? null : this.cast(written.to, value, written);
      }
      case "binary": {
        const left = this.value(written.left);
        const right = this.value(written.right);
        if (left === null || right === null) return null;
        return this.binary(written.op, left, right, written);
      }
      case "choose":
        return this.choose(written);
      case "call":
        return this.call(written);
    }
  }

  private unary(written: Expression & { kind: "unary" }): Value | null {
    const value = this.value(written.of);
    if (value === null) return null;
    const { op } = written;
    const { kind, constant } = value;
    if (op === "!" && kind === "bool") {
      return this.computed("bool", () => {
        value.push("bool");
        this.out.emit(Op.not, 0);
      });
    }
    if (op !== "!" && isNumber(kind)) {
      if (op === "+") return value;
      if (constant !== undefined) {
        return this.constant(kind, isReal(kind) ? -constant : -constant | 0);
      }
      const type = kind as BoxType;
      return this.computed(type, () => {
        value.push(type);
        this.out.emit(type === "real" ? Op.fneg : Op.neg, 0);
      });
    }
    this.context.report("typeMismatch", written, op);
    return null;
  }

  private cast(to: BoxType, value: Value, at: Place): Value {
    const real = isReal(value.kind);
    // Rounding a constant that no whole number holds would fault at each run.
    const rounded = to === "int" || to === "dint" || to === "time";
    if (rounded && real && value.constant !== undefined) {
      if (!fitsDint(Math.round(Math.fround(value.constant)))) {
        this.context.report("typeMismatch", at, to);
      }
    }
    return this.computed(to, () => {
      if (to === "real") {
        value.push("real");
        return;
      }
      if (real) {
        value.push("real");
        if (to === "bool") {
          this.out.push(0);
          this.out.emit(Op.fne, -1);
          return;
        }
        this.out.emit(Op.ftoi, 0);
      } else {
        value.push(value.kind === "integer" ? "dint" : (value.kind as BoxType));
        if (to === "bool") this.out.emit(Op.itobool, 0);
      }
      if (to === "int") this.out.emit(Op.itoint, 0);
    });
  }

  private binary(op: string, left: Value, right: Value, at: Place): Value | null {
    const { report } = this.context;
    const wrong = () => {
      report("typeMismatch", at, op);
      return null;
    };
    if (op === "&&" || op === "||") {
      if (left.kind !== "bool" || right.kind !== "bool") return wrong();
      return this.logic(op, left, right);
    }
    if (["==", "!=", "<", "<=", ">", ">="].includes(op)) {
      const type = meet(left, right);
      if (type === null || (type === "bool" && op !== "==" && op !== "!=")) return wrong();
      return this.computed("bool", () => {
        left.push(type);
        right.push(type);
        this.out.emit((type === "real" ? kRealOps : kWholeOps)[op]!, -1);
      });
    }
    // Arithmetic. A divisor written as zero is refused; one that a loop brings to zero
    // is judged when the program runs, as it may never be reached.
    const divides = op === "/" || op === "%";
    const written = right.kind === "integer" || right.kind === "fraction";
    if (divides && written && right.constant === 0) {
      report("divisionByZero", at, op);
      return null;
    }
    const zero = divides && right.constant === 0;
    let type = meet(left, right);
    const times = [left.kind, right.kind].filter((kind) => kind === "time").length;
    if (times > 0 || type === "time") {
      // A time is added to or taken from a time, multiplied or divided by a whole number.
      const scaled =
        (op === "*" && times === 1 && (isWhole(left.kind) || isWhole(right.kind))) ||
        (op === "/" && left.kind === "time" && isWhole(right.kind));
      if (!scaled && !((op === "+" || op === "-") && type === "time")) return wrong();
      type = "time";
    }
    if (type === null || type === "bool" || (type === "real" && op === "%")) return wrong();
    const found = type;
    if (left.kind === "integer" && right.kind === "integer" && !zero) {
      return this.constant("integer", folded(op, left.constant!, right.constant!));
    }
    const value = this.computed(found, () => {
      left.push(found);
      right.push(found);
      this.out.emit((found === "real" ? kRealOps : kWholeOps)[op]!, -1);
    });
    // The variable of a loop and constants make a constant too.
    const known = left.constant !== undefined && right.constant !== undefined;
    if (found !== "real" && known && !zero) {
      const constant = folded(op, left.constant!, right.constant!);
      return { ...this.constant(found, constant) };
    }
    return value;
  }

  // && and || work out their right side only when it decides, as in C.
  private logic(op: "&&" | "||", left: Value, right: Value): Value {
    return this.computed("bool", () => {
      const { out } = this;
      left.push("bool");
      const other = out.jump(Op.jz, -1);
      if (op === "&&") right.push("bool");
      else out.push(1);
      const end = out.jump(Op.jmp, 0);
      out.land(other);
      out.leave(1); // the other way has not pushed its value
      if (op === "&&") out.push(0);
      else right.push("bool");
      out.land(end);
    });
  }

  private choose(written: Expression & { kind: "choose" }): Value | null {
    const test = this.value(written.test);
    const yes = this.value(written.yes);
    const no = this.value(written.no);
    if (test === null || yes === null || no === null) return null;
    const type = meet(yes, no);
    if (test.kind !== "bool" || type === null) {
      this.context.report("typeMismatch", written, "?");
      return null;
    }
    return this.computed(type, () => {
      const { out } = this;
      test.push("bool");
      const other = out.jump(Op.jz, -1);
      yes.push(type);
      const end = out.jump(Op.jmp, 0);
      out.land(other);
      out.leave(1);
      no.push(type);
      out.land(end);
    });
  }

  private call(written: Expression & { kind: "call" }): Value | null {
    const { report } = this.context;
    const name = written.name.toLowerCase();
    const takes: Record<string, number> = { abs: 1, min: 2, max: 2, limit: 3 };
    const values = written.args.map((arg) => this.value(arg));
    if (!Object.hasOwn(takes, name)) {
      report("unknownName", written, written.name);
      return null;
    }
    if (values.includes(null)) return null;
    const args = values as Value[];
    if (args.length !== takes[name]) {
      report("badCall", written, written.name);
      return null;
    }
    const type = meet(...args);
    if (type === null || type === "bool" || (name === "abs" && type === "time")) {
      report("typeMismatch", written, written.name);
      return null;
    }
    const found = type;
    const ops = found === "real" ? kRealOps : kWholeOps;
    return this.computed(found, () => {
      if (name === "limit") {
        // limit(low, value, high)
        args[1]!.push(found);
        args[0]!.push(found);
        this.out.emit(ops.max!, -1);
        args[2]!.push(found);
        this.out.emit(ops.min!, -1);
        return;
      }
      args.forEach((arg) => arg.push(found));
      this.out.emit(ops[name]!, name === "abs" ? 0 : -1);
    });
  }
}

export function writeBox(tree: Statement[], context: BoxContext): void {
  new Writer(context).body(tree);
}
