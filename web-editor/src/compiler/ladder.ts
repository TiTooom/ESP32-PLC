// The instructions of ladder networks, for the stack machine of the engine.
import type { Block, Coil, Compare, Comparison, Element, Network } from "../model/project.ts";
import type { ErrorCode } from "../model/project_check.ts";
import { Area, Op, kLimits } from "./binary.ts";
import type { Instruction } from "./binary.ts";
import { comparedAs, isFailure, loadAs, pinOf } from "./operands.ts";
import type { Names } from "./operands.ts";

export type Report = (code: ErrorCode, at: string) => void;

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

function holdsBlock(element: Element): boolean {
  switch (element.kind) {
    case "block":
      return true;
    case "series":
      return element.items.some(holdsBlock);
    case "parallel":
      return element.branches.some(holdsBlock);
    default:
      return false;
  }
}

export class LadderCode {
  readonly code: Instruction[] = [];
  // Memory bits that keep the power at the start of the parallels that hold blocks.
  keptBits = 0;
  private readonly names: Names;
  private readonly firstKept: number;
  private level = 0; // of such parallels, one within another
  private depth = 0;
  private deepest = 0;
  private report: Report = () => {};

  // firstKept: the first memory bit that no variable uses.
  constructor(names: Names, firstKept: number) {
    this.names = names;
    this.firstKept = firstKept;
  }

  // The power of a network is worked out once, then given to each output in turn.
  network(network: Network, report: Report): void {
    this.report = report;
    this.deepest = 0;
    if (holdsBlock(network.logic)) {
      this.push(1);
      this.pass(network.logic, "logic");
    } else {
      this.truth(network.logic, "logic");
    }
    network.outputs.forEach((output, i) => {
      if (i < network.outputs.length - 1) this.emit(Op.dup, 1);
      this.output(output, `outputs[${i}]`);
    });
    if (this.deepest > kLimits.stackDepth) report("tooComplex", "logic");
  }

  end(): void {
    this.emit(Op.end, 0);
  }

  // change: what the instruction adds to the stack.
  private emit(op: number, change: number, a = 0, b = 0, c = 0): void {
    this.code.push({ op, a, b, c });
    this.depth += change;
    this.deepest = Math.max(this.deepest, this.depth);
  }

  private add({ op, a, b, c }: Instruction): void {
    this.emit(op, 1, a, b, c);
  }

  private push(value: number): void {
    this.emit(Op.push, 1, 0, 0, value);
  }

  // Takes the power on the stack through an element, and leaves the power after it.
  private pass(element: Element, at: string): void {
    // Without a block, the element is a condition added to the power.
    if (!holdsBlock(element)) {
      this.truth(element, at);
      this.emit(Op.and, -1);
      return;
    }
    switch (element.kind) {
      case "series":
        element.items.forEach((item, i) => this.pass(item, `${at}.items[${i}]`));
        break;
      case "parallel": {
        // Each branch starts with the same power, kept aside: blocks must receive it.
        const kept = this.firstKept + this.level++;
        this.keptBits = Math.max(this.keptBits, this.level);
        this.emit(Op.store, -1, Area.m, kept);
        element.branches.forEach((branch, i) => {
          this.emit(Op.load, 1, Area.m, kept);
          this.pass(branch, `${at}.branches[${i}]`);
          if (i > 0) this.emit(Op.or, -1);
        });
        this.level--;
        break;
      }
      case "block":
        this.block(element, at);
        break;
      default:
        break; // holds no block
    }
  }

  // Pushes whether an element without any block lets the power through.
  private truth(element: Element, at: string): void {
    switch (element.kind) {
      case "contact": {
        const value = this.names.value(element.operand);
        if (isFailure(value) || value.kind !== "BOOL") {
          this.report(isFailure(value) ? value : "notBoolean", `${at}.operand`);
          this.push(0);
          break;
        }
        this.add(value.load);
        if (element.negated === true) this.emit(Op.not, 0);
        break;
      }
      case "compare":
        this.compare(element, at);
        break;
      case "series":
        this.chain(element.items, `${at}.items`, Op.and);
        break;
      case "parallel":
        this.chain(element.branches, `${at}.branches`, Op.or);
        break;
      default:
        break; // blocks go through pass
    }
  }

  private chain(elements: Element[], at: string, join: number): void {
    // An empty series is a wire.
    if (elements.length === 0) this.push(1);
    elements.forEach((element, i) => {
      this.truth(element, `${at}[${i}]`);
      if (i > 0) this.emit(join, -1);
    });
  }

  private compare(element: Compare, at: string): void {
    const left = this.names.value(element.left);
    const right = this.names.value(element.right);
    if (isFailure(left) || isFailure(right)) {
      if (isFailure(left)) this.report(left, `${at}.left`);
      if (isFailure(right)) this.report(right, `${at}.right`);
      this.push(0);
      return;
    }
    const type = comparedAs(left, right);
    const ordered = element.op !== "=" && element.op !== "<>";
    if (type === null || (type === "BOOL" && ordered)) {
      this.report("typeMismatch", at);
      this.push(0);
      return;
    }
    this.add(loadAs(left, type)!);
    this.add(loadAs(right, type)!);
    this.emit((type === "REAL" ? kReal : kInteger)[element.op], -1);
  }

  // Takes the power off the stack as the input of the block, and pushes its output.
  private block(element: Block, at: string): void {
    const instance = this.names.instance(element.name);
    if (instance === undefined) return; // already reported
    const { block, index } = instance;
    const first = (direction: string) =>
      block.pins.findIndex((pin) => pin.direction === direction && pin.type === "BOOL");
    const powerIn = first("in");
    const powerOut = first("out");

    const given = new Map<number, string>(); // pin to the key that names it
    for (const key of Object.keys(element.pins)) {
      const pin = pinOf(block, key);
      if (pin < 0) this.report("unknownPin", `${at}.pins.${key}`);
      else if (pin === powerIn) this.report("powerPin", `${at}.pins.${key}`);
      else if (given.has(pin)) this.report("duplicateName", `${at}.pins.${key}`);
      else given.set(pin, key);
    }

    if (powerIn >= 0) this.emit(Op.setPin, -1, powerIn, index);
    else this.emit(Op.drop, -1);
    block.pins.forEach((pin, number) => {
      if (pin.direction !== "in" || number === powerIn) return;
      const key = given.get(number);
      if (key === undefined) {
        // An open boolean stays false; a number cannot be guessed.
        if (pin.type !== "BOOL") this.report("missingPin", `${at}.pins`);
        return;
      }
      const value = this.names.value(element.pins[key]!);
      const load = isFailure(value) ? null : loadAs(value, pin.type);
      if (load === null) {
        this.report(isFailure(value) ? value : "typeMismatch", `${at}.pins.${key}`);
        return;
      }
      this.add(load);
      this.emit(Op.setPin, -1, number, index);
    });
    this.emit(Op.call, 0, 0, index);
    block.pins.forEach((pin, number) => {
      const key = given.get(number);
      if (pin.direction !== "out" || key === undefined) return;
      const target = this.names.target(element.pins[key]!);
      // A whole number may be written into a wider one.
      const fits =
        !isFailure(target) &&
        (target.type === pin.type || (pin.type === "INT" && target.type === "DINT"));
      if (isFailure(target) || !fits) {
        this.report(isFailure(target) ? target : "typeMismatch", `${at}.pins.${key}`);
        return;
      }
      this.emit(Op.getPin, 1, number, index);
      this.emit(Op.store, -1, target.area, target.index);
    });
    if (powerOut >= 0) this.emit(Op.getPin, 1, powerOut, index);
    else this.push(0);
  }

  // Takes the power off the stack.
  private output(output: Coil, at: string): void {
    if (output.when !== undefined) this.pass(output.when, `${at}.when`);
    const target = this.names.target(output.target);
    if (isFailure(target) || target.type !== "BOOL") {
      this.report(isFailure(target) ? target : "notBoolean", `${at}.target`);
      this.emit(Op.drop, -1);
      return;
    }
    if (output.kind === "coil") {
      if (output.negated === true) this.emit(Op.not, 0);
    } else {
      // Set: the target or the power. Reset: the target and not the power.
      if (output.kind === "reset") this.emit(Op.not, 0);
      this.emit(Op.load, 1, target.area, target.index);
      this.emit(output.kind === "set" ? Op.or : Op.and, -1);
    }
    this.emit(Op.store, -1, target.area, target.index);
  }
}
