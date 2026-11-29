// The instructions of ladder networks, for the stack machine of the engine.
import type { Block, Coil, Compare, Element, Network } from "../model/project.ts";
import type { ErrorCode } from "../model/project_check.ts";
import type { Assembler } from "./assembler.ts";
import { Area, Op, kLimits } from "./binary.ts";
import { comparedAs, comparisonOp, isFailure, loadAs, pinOf } from "./operands.ts";
import type { Instance, Names } from "./operands.ts";

export type Report = (code: ErrorCode, at: string) => void;

// Writes the code of one instance of a code box.
export type RunBox = (instance: Instance) => void;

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
  // Memory bits that keep the power at the start of the parallels that hold blocks.
  keptBits = 0;
  private readonly out: Assembler;
  private readonly names: Names;
  private readonly firstKept: number;
  private level = 0; // of such parallels, one within another
  private report: Report = () => {};

  private readonly runBox: RunBox;

  // firstKept: the first memory bit that no variable uses.
  constructor(out: Assembler, names: Names, firstKept: number, runBox: RunBox) {
    this.runBox = runBox;
    this.out = out;
    this.names = names;
    this.firstKept = firstKept;
  }

  // The power of a network is worked out once, then given to each output in turn.
  network(network: Network, report: Report): void {
    this.report = report;
    this.out.measure();
    if (holdsBlock(network.logic)) {
      this.out.push(1);
      this.pass(network.logic, "logic");
    } else {
      this.truth(network.logic, "logic");
    }
    network.outputs.forEach((output, i) => {
      if (i < network.outputs.length - 1) this.emit(Op.dup, 1);
      this.output(output, `outputs[${i}]`);
    });
    if (this.out.measure() > kLimits.stackDepth) report("tooComplex", "logic");
  }

  private emit(op: number, change: number, a = 0, b = 0, c = 0): void {
    this.out.emit(op, change, a, b, c);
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
          this.out.push(0);
          break;
        }
        this.out.add(value.load);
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
    if (elements.length === 0) this.out.push(1);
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
      this.out.push(0);
      return;
    }
    const type = comparedAs(left, right);
    const ordered = element.op !== "=" && element.op !== "<>";
    if (type === null || (type === "BOOL" && ordered)) {
      this.report("typeMismatch", at);
      this.out.push(0);
      return;
    }
    this.out.add(loadAs(left, type)!);
    this.out.add(loadAs(right, type)!);
    this.emit(comparisonOp(element.op, type), -1);
  }

  // Takes the power off the stack as the input of the block, and pushes its output.
  private block(element: Block, at: string): void {
    const instance = this.names.instance(element.name);
    if (instance === undefined) return; // already reported
    const { block, index, cells } = instance;
    const first = (direction: string) =>
      block.pins.findIndex((pin) => pin.direction === direction && pin.type === "BOOL");
    // A box that is an action runs while it has power, which passes it.
    const action = block.action === true;
    const powerIn = action ? -1 : first("in");
    const powerOut = action ? -1 : first("out");
    // A box without a boolean output passes the power on.
    const passes = cells !== undefined && powerOut < 0;
    // Pops a value into a pin, and pushes the value of a pin.
    const set = (pin: number) => {
      if (cells === undefined) return this.emit(Op.setPin, -1, pin, index);
      this.emit(Op.store, -1, Area.d, cells[pin]!);
    };
    const get = (pin: number) => {
      if (cells === undefined) return this.emit(Op.getPin, 1, pin, index);
      this.emit(Op.load, 1, Area.d, cells[pin]!);
    };

    const given = new Map<number, string>(); // pin to the key that names it
    for (const key of Object.keys(element.pins)) {
      const pin = pinOf(block, key);
      if (pin < 0) this.report("unknownPin", `${at}.pins.${key}`);
      else if (pin === powerIn) this.report("powerPin", `${at}.pins.${key}`);
      else if (given.has(pin)) this.report("duplicateName", `${at}.pins.${key}`);
      else given.set(pin, key);
    }

    let skip: number | null = null;
    if (action) {
      this.emit(Op.dup, 1);
      skip = this.out.jump(Op.jz, -1);
    } else if (powerIn >= 0) {
      if (passes) this.emit(Op.dup, 1);
      set(powerIn);
    } else if (!passes) {
      this.emit(Op.drop, -1);
    }
    block.pins.forEach((pin, number) => {
      if (pin.direction !== "in" || number === powerIn) return;
      const key = given.get(number);
      if (key === undefined) {
        // An open boolean stays false; a number cannot be guessed.
        if (pin.type !== "BOOL") this.report("missingPin", `${at}.pins`);
        else if (cells !== undefined) {
          this.out.push(0);
          set(number);
        }
        return;
      }
      const value = this.names.value(element.pins[key]!);
      const load = isFailure(value) ? null : loadAs(value, pin.type);
      if (load === null) {
        this.report(isFailure(value) ? value : "typeMismatch", `${at}.pins.${key}`);
        return;
      }
      this.out.add(load);
      set(number);
    });
    if (cells === undefined) this.emit(Op.call, 0, 0, index);
    else this.runBox(instance);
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
      get(number);
      this.emit(Op.store, -1, target.area, target.index);
    });
    if (skip !== null) this.out.land(skip);
    else if (powerOut >= 0) get(powerOut);
    else if (!passes) this.out.push(0);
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
