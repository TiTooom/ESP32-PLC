// The virtual machine of the engine (firmware/lib/core/src/plc/vm.cpp) in the browser: the
// simulator runs a program binary as the board does. The tests compare both.
import { Area, Op, kLimits } from "../compiler/binary.ts";
import type { Instruction } from "../compiler/binary.ts";
import type { PinInfo } from "../compiler/catalog.ts";
import { kStandardBlocks } from "../compiler/catalog.ts";
import { kBlockSteps, newState } from "./blocks.ts";
import type { BlockState, BlockStep } from "./blocks.ts";
import type { Loaded } from "./read.ts";

export type FaultCode = "divisionByZero" | "invalidReal" | "loopLimit" | "internal";

// What stops a program: the engine goes to its fault state.
export class Fault extends Error {
  readonly code: FaultCode;
  readonly instruction: number;
  constructor(code: FaultCode, instruction: number) {
    super(code);
    this.code = code;
    this.instruction = instruction;
  }
}

interface Instance {
  step: BlockStep;
  types: PinInfo["type"][];
  pins: Int32Array;
  state: BlockState;
}

const clampToInt = (value: number) => Math.max(-32768, Math.min(32767, value));

// A value crossing a pin: BOOL is 0 or 1, INT is clamped.
const pinValue = (type: PinInfo["type"], value: number) =>
  type === "BOOL" ? Number(value !== 0) : type === "INT" ? clampToInt(value) : value;

const bits = new Int32Array(1);
const real = new Float32Array(bits.buffer);
const toReal = (cell: number) => ((bits[0] = cell), real[0]!);
const fromReal = (value: number) => ((real[0] = value), bits[0]!);
const isFiniteCell = (cell: number) => (cell & 0x7f800000) !== 0x7f800000;

export class Machine {
  readonly inputs = new Uint8Array(kLimits.bits);
  readonly outputs = new Uint8Array(kLimits.bits);
  readonly memory = new Uint8Array(kLimits.bits);
  readonly inputWords = new Int16Array(kLimits.words);
  readonly outputWords = new Int16Array(kLimits.words);
  readonly data = new Int32Array(kLimits.dataCells);
  private readonly program: Loaded;
  private instances: Instance[] = [];

  // Throws for a block that the simulator does not have.
  constructor(program: Loaded) {
    this.program = program;
    this.reset();
  }

  // As a run starts: the initial values, zero elsewhere. The inputs stay.
  reset(): void {
    this.outputs.fill(0);
    this.memory.fill(0);
    this.outputWords.fill(0);
    this.data.fill(0);
    this.data.set(this.program.data);
    this.instances = this.program.blocks.map(({ typeKey, version }) => {
      const step = kBlockSteps.get(typeKey);
      const block = kStandardBlocks.find((type) => type.key === typeKey);
      if (step === undefined || block === undefined || version !== block.version) {
        throw new RangeError(`block ${typeKey} is not simulated`);
      }
      return {
        step,
        types: block.pins.map((pin) => pin.type),
        pins: new Int32Array(kLimits.pins),
        state: newState(),
      };
    });
  }

  // The value at an address such as "I0" or "D17", as the live view reads it.
  read(address: string): number {
    const found = /^(IW|QW|I|Q|M|D)([0-9]+)$/.exec(address);
    if (found === null) return 0;
    const areas = {
      I: this.inputs, Q: this.outputs, M: this.memory,
      IW: this.inputWords, QW: this.outputWords, D: this.data,
    };
    return areas[found[1] as keyof typeof areas][Number(found[2])] ?? 0;
  }

  // Sets a memory bit or a data cell, as "M0" or "D3". Ignored for anything else.
  write(address: string, value: number): void {
    const found = /^(M|D)([0-9]+)$/.exec(address);
    if (found === null) return;
    this.store(found[1] === "M" ? Area.m : Area.d, Number(found[2]), value);
  }

  // One run of the program, at a time in milliseconds. Throws a Fault.
  run(now: number): void {
    const { code } = this.program;
    const stack: number[] = [];
    const returns = new Int32Array(kLimits.loops); // of each LOOP in this scan
    let at = 0;
    const fail = (fault: FaultCode): never => {
      throw new Fault(fault, at);
    };
    const pop = (): number => stack.pop() ?? fail("internal");
    const push = (value: number) => {
      if (stack.length >= kLimits.stackDepth) fail("internal");
      stack.push(value | 0);
    };
    for (let next = 0; at < code.length; at = next) {
      const instruction = code[at]!;
      const { op, c } = instruction;
      next = at + 1;
      if (op === Op.end) {
        if (stack.length !== 0) fail("internal");
        return;
      }
      if (op === Op.jmp || op === Op.jz) {
        if (c <= at || c >= code.length) fail("internal");
        if (op === Op.jmp || pop() === 0) next = c;
        continue;
      }
      if (op === Op.loop) {
        const { a, b } = instruction;
        if (a >= kLimits.loops || c < 0 || c >= at) fail("internal");
        if (returns[a]! >= b) fail("loopLimit");
        returns[a]!++;
        next = c;
        continue;
      }
      this.execute(instruction, now, push, pop, fail);
    }
    fail("internal");
  }

  private execute(
    { op, a, b, c }: Instruction,
    now: number,
    push: (value: number) => void,
    pop: () => number,
    fail: (fault: FaultCode) => never,
  ): void {
    // Two values taken off the stack, the top one second.
    const two = (made: (x: number, y: number) => number) => {
      const y = pop();
      const x = pop();
      push(made(x, y));
    };
    // The same for REAL values, whose result must be finite.
    const reals = (made: (x: number, y: number) => number) =>
      two((x, y) => {
        const cell = fromReal(made(toReal(x), toReal(y)));
        return isFiniteCell(cell) ? cell : fail("invalidReal");
      });
    const compare = (made: (x: number, y: number) => boolean) =>
      two((x, y) => Number(made(toReal(x), toReal(y))));
    const one = (made: (x: number) => number) => push(made(pop()));
    const finite = (x: number) => (isFiniteCell(x) ? x : fail("invalidReal"));

    switch (op) {
      case Op.nop:
        return;
      case Op.push:
        return push(c);
      case Op.load:
        return push(this.load(a, b) ?? fail("internal"));
      case Op.store:
        if (!this.store(a, b, pop())) fail("internal");
        return;
      case Op.dup: {
        const top = pop();
        push(top);
        return push(top);
      }
      case Op.drop:
        pop();
        return;
      case Op.swap: {
        const y = pop();
        const x = pop();
        push(y);
        return push(x);
      }
      case Op.sel: {
        const condition = pop();
        const yes = pop();
        const no = pop();
        return push(condition !== 0 ? yes : no);
      }
      case Op.and:
        return two((x, y) => Number(x !== 0 && y !== 0));
      case Op.or:
        return two((x, y) => Number(x !== 0 || y !== 0));
      case Op.xor:
        return two((x, y) => Number((x !== 0) !== (y !== 0)));
      case Op.not:
        return one((x) => Number(x === 0));
      case Op.add:
        return two((x, y) => x + y);
      case Op.sub:
        return two((x, y) => x - y);
      case Op.mul:
        return two(Math.imul);
      case Op.div:
        return two((x, y) => (y === 0 ? fail("divisionByZero") : Math.trunc(x / y)));
      case Op.mod:
        return two((x, y) => (y === 0 ? fail("divisionByZero") : y === -1 ? 0 : x % y));
      case Op.neg:
        return one((x) => -x);
      case Op.abs:
        return one((x) => (x < 0 ? -x : x));
      case Op.min:
        return two(Math.min);
      case Op.max:
        return two(Math.max);
      case Op.eq:
        return two((x, y) => Number(x === y));
      case Op.ne:
        return two((x, y) => Number(x !== y));
      case Op.lt:
        return two((x, y) => Number(x < y));
      case Op.le:
        return two((x, y) => Number(x <= y));
      case Op.gt:
        return two((x, y) => Number(x > y));
      case Op.ge:
        return two((x, y) => Number(x >= y));
      case Op.fadd:
        return reals((x, y) => x + y);
      case Op.fsub:
        return reals((x, y) => x - y);
      case Op.fmul:
        return reals((x, y) => x * y);
      case Op.fdiv:
        return reals((x, y) => (y === 0 ? fail("divisionByZero") : x / y));
      case Op.fmin:
      case Op.fmax:
        return two((x, y) => {
          finite(x);
          finite(y);
          const [first, second] = [toReal(x), toReal(y)];
          // The first one when neither is smaller, as the engine does: -0 and 0.
          const taken = op === Op.fmin ? second < first : first < second;
          return taken ? y : x;
        });
      case Op.fneg:
        return one((x) => finite(x) ^ 0x80000000);
      case Op.fabs:
        return one((x) => finite(x) & 0x7fffffff);
      case Op.feq:
        return compare((x, y) => x === y);
      case Op.fne:
        return compare((x, y) => x !== y);
      case Op.flt:
        return compare((x, y) => x < y);
      case Op.fle:
        return compare((x, y) => x <= y);
      case Op.fgt:
        return compare((x, y) => x > y);
      case Op.fge:
        return compare((x, y) => x >= y);
      case Op.itof:
        return one(fromReal);
      case Op.ftoi:
        return one((x) => {
          const value = toReal(finite(x));
          // The nearest, halves away from zero.
          let rounded = Math.trunc(value);
          if (value - rounded >= 0.5) rounded += 1;
          else if (value - rounded <= -0.5) rounded -= 1;
          const held = rounded >= -2147483648 && rounded < 2147483648;
          return held ? rounded : fail("invalidReal");
        });
      case Op.itoint:
        return one(clampToInt);
      case Op.itobool:
        return one((x) => Number(x !== 0));
      case Op.setPin:
      case Op.getPin:
      case Op.call: {
        const instance = this.instances[b] ?? fail("internal");
        if (op === Op.call) return instance.step(instance.state, instance.pins, now >>> 0);
        const type = instance.types[a] ?? fail("internal");
        if (op === Op.getPin) return push(pinValue(type, instance.pins[a]!));
        instance.pins[a] = pinValue(type, pop());
        return;
      }
      default:
        return fail("internal");
    }
  }

  private load(area: number, index: number): number | undefined {
    const held = [
      this.inputs, this.outputs, this.memory, this.inputWords, this.outputWords, this.data,
    ][area];
    return held?.[index];
  }

  // False for what cannot be written.
  private store(area: number, index: number, value: number): boolean {
    const bit = area === Area.q ? this.outputs : area === Area.m ? this.memory : null;
    if (bit !== null && index < bit.length) bit[index] = Number(value !== 0);
    else if (area === Area.qw && index < this.outputWords.length) {
      this.outputWords[index] = clampToInt(value);
    } else if (area === Area.d && index < this.data.length) this.data[index] = value;
    else return false;
    return true;
  }
}
