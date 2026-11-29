// The instructions of a program as they are written, with what they ask of the stack.
import { Op } from "./binary.ts";
import type { Instruction } from "./binary.ts";

export class Assembler {
  readonly code: Instruction[] = [];
  private depth = 0;
  private deepest = 0;

  // change: what the instruction adds to the stack.
  emit(op: number, change: number, a = 0, b = 0, c = 0): void {
    this.code.push({ op, a, b, c });
    this.depth += change;
    this.deepest = Math.max(this.deepest, this.depth);
  }

  // An instruction that pushes one value.
  add({ op, a, b, c }: Instruction): void {
    this.emit(op, 1, a, b, c);
  }

  push(value: number): void {
    this.emit(Op.push, 1, 0, 0, value);
  }

  // A jump forward, to be told where it lands. Gives its place.
  jump(op: number, change: number): number {
    this.emit(op, change);
    return this.code.length - 1;
  }

  // Back to an instruction written, at most `limit` times a scan.
  back(target: number, counter: number, limit: number): void {
    this.emit(Op.loop, 0, counter, limit, target);
  }

  // The jump at a place leads to the next instruction written.
  land(place: number): void {
    this.code[place]!.c = this.code.length;
  }

  // What was pushed on a way that the code written next does not come from.
  leave(values: number): void {
    this.depth -= values;
  }

  // The deepest the stack has been since the last measure, which goes on.
  peak(): number {
    return this.deepest;
  }

  // Counts again a depth reached before the last measure.
  reach(depth: number): void {
    this.deepest = Math.max(this.deepest, depth);
  }

  // The deepest the stack has been since the former call.
  measure(): number {
    const found = this.deepest;
    this.deepest = this.depth;
    return found;
  }
}
