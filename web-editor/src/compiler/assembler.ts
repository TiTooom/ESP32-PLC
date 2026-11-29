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

  // The deepest the stack has been since the former call.
  measure(): number {
    const found = this.deepest;
    this.deepest = this.depth;
    return found;
  }
}
