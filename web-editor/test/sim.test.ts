// The simulator against the engine: the same binary, the same inputs and times, must give
// the same values, cycle by cycle.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { Area, Op, emptyProgram, writeProgram } from "../src/compiler/binary.ts";
import type { Instruction, ProgramImage } from "../src/compiler/binary.ts";
import { kStandardBlocks } from "../src/compiler/catalog.ts";
import { Fault, Machine } from "../src/sim/machine.ts";
import { readProgram } from "../src/sim/read.ts";
import { compilerFound, runOnEngine } from "./engine.ts";
import type { Step } from "./engine.ts";
import { randomFrom } from "./random.ts";

type Random = (limit: number) => number;

// Runs the simulator and notes what the engine must then show.
function compare(binary: Uint8Array, scans: { ms: number; inputs: number[] }[], addresses: string[]) {
  const machine = new Machine(readProgram(binary));
  let now = 0;
  const steps: Step[] = [];
  for (const { ms, inputs } of scans) {
    now += ms;
    machine.inputs.set(inputs);
    const set = Object.fromEntries(inputs.map((value, i) => [`%I${i}`, value]));
    try {
      machine.run(now);
    } catch (error) {
      assert.ok(error instanceof Fault, String(error));
      assert.notEqual(error.code, "internal");
      steps.push({ ms, set, state: "FAULT" });
      break;
    }
    const expect = Object.fromEntries(addresses.map((a) => [`%${a}`, machine.read(a)]));
    steps.push({ ms, set, expect });
  }
  assert.equal(runOnEngine(binary, steps), null);
}

// Values at the limits, where two implementations differ if they differ at all.
const kSpecial = [
  0, 1, -1, 2, 7, 32767, -32768, 32768, 2147483647, -2147483648,
  // REAL bit patterns: 0.5, -0.5, 1.5, 2.5, -2.5, -0, the largest, infinities, NaN, 2^31.
  0x3f000000, -0x41000000, 0x3fc00000, 0x40200000, -0x3fe00000, -0x80000000, 0x7f7fffff,
  0x7f800000, -0x800000, 0x7fc00000, 0x4f000000, 0x4effffff, 0x33800000, 0x4b000001,
];

const kBinary = [
  Op.and, Op.or, Op.xor, Op.add, Op.sub, Op.mul, Op.div, Op.mod, Op.min, Op.max,
  Op.eq, Op.ne, Op.lt, Op.le, Op.gt, Op.ge, Op.fadd, Op.fsub, Op.fmul, Op.fdiv,
  Op.fmin, Op.fmax, Op.feq, Op.fne, Op.flt, Op.fle, Op.fgt, Op.fge,
];
const kUnary = [
  Op.not, Op.neg, Op.abs, Op.fneg, Op.fabs, Op.itof, Op.ftoi, Op.itoint, Op.itobool,
];

// A program of random expressions, each stored in its own cell.
function arithmetic(random: Random): ProgramImage {
  const code: Instruction[] = [];
  const add = (op: number, a = 0, b = 0, c = 0) => code.push({ op, a, b, c });
  const value = () =>
    random(3) === 0 ? (random(0x10000) << 16) | random(0x10000) : kSpecial[random(kSpecial.length)]!;
  for (let cell = 0; cell < 24; cell++) {
    let depth = 0;
    for (let i = 3 + random(8); i > 0; i--) {
      const roll = random(10);
      if (depth >= 2 && roll < 4) {
        add(kBinary[random(kBinary.length)]!);
        depth--;
      } else if (depth >= 1 && roll < 6) {
        add(kUnary[random(kUnary.length)]!);
      } else if (depth >= 3 && roll === 6) {
        add(Op.sel);
        depth -= 2;
      } else if (depth >= 2 && roll === 7) {
        add(Op.swap);
      } else if (depth >= 1 && depth < 8 && roll === 8) {
        add(Op.dup);
        depth++;
      } else if (depth < 8) {
        add(Op.push, 0, 0, value());
        depth++;
      }
    }
    if (depth === 0) {
      add(Op.push, 0, 0, value());
      depth = 1;
    }
    for (; depth > 1; depth--) add(Op.drop);
    add(Op.store, Area.d, cell);
  }
  add(Op.end);
  return { ...emptyProgram(), code, data: Array.from({ length: 24 }, () => 0) };
}

// A program that calls every standard block with its inputs taken from the board's.
function blocks(random: Random): ProgramImage {
  const code: Instruction[] = [];
  const add = (op: number, a = 0, b = 0, c = 0) => code.push({ op, a, b, c });
  const entries: ProgramImage["blocks"] = [];
  let cell = 0;
  for (let index = 0; index < 18; index++) {
    const block = kStandardBlocks[index % kStandardBlocks.length]!;
    entries.push({ typeKey: block.key, version: block.version });
    block.pins.forEach((pin, number) => {
      if (pin.direction !== "in") return;
      if (pin.type === "BOOL") add(Op.load, Area.i, random(4));
      else add(Op.push, 0, 0, [-5, 0, 1, 2, 3, 25, 60][random(7)]!);
      add(Op.setPin, number, index);
    });
    add(Op.call, 0, index);
    block.pins.forEach((pin, number) => {
      if (pin.direction !== "out") return;
      add(Op.getPin, number, index);
      add(Op.store, Area.d, cell++);
    });
  }
  add(Op.end);
  const data = Array.from({ length: cell }, () => 0);
  return { ...emptyProgram(), inputBits: 4, code, blocks: entries, data };
}

describe("the simulator", { skip: !compilerFound }, () => {
  test("computes as the engine does, faults included", () => {
    const random = randomFrom(71);
    for (let round = 0; round < 120; round++) {
      const image = arithmetic(random);
      const cells = image.data.map((_, i) => `D${i}`);
      compare(writeProgram(image), [{ ms: 10, inputs: [] }], cells);
    }
  });

  test("runs the blocks as the engine does, whatever the times", () => {
    const random = randomFrom(73);
    for (let round = 0; round < 40; round++) {
      const image = blocks(random);
      const inputs = [0, 0, 0, 0];
      const scans = Array.from({ length: 40 }, () => {
        const changed = random(4);
        inputs[changed] = 1 - inputs[changed]!;
        return { ms: [0, 1, 2, 10, 25, 61, 5000][random(7)]!, inputs: [...inputs] };
      });
      compare(writeProgram(image), scans, image.data.map((_, i) => `D${i}`));
    }
  });

  test("keeps its inputs and starts again from the initial values", () => {
    const image: ProgramImage = {
      ...emptyProgram(),
      inputBits: 1,
      outputBits: 1,
      data: [5],
      code: [
        { op: Op.load, a: Area.d, b: 0, c: 0 },
        { op: Op.push, a: 0, b: 0, c: 1 },
        { op: Op.add, a: 0, b: 0, c: 0 },
        { op: Op.store, a: Area.d, b: 0, c: 0 },
        { op: Op.load, a: Area.i, b: 0, c: 0 },
        { op: Op.store, a: Area.q, b: 0, c: 0 },
        { op: Op.end, a: 0, b: 0, c: 0 },
      ],
    };
    const machine = new Machine(readProgram(writeProgram(image)));
    machine.inputs[0] = 1;
    machine.run(10);
    machine.run(20);
    assert.deepEqual([machine.read("D0"), machine.read("Q0")], [7, 1]);
    machine.reset();
    assert.deepEqual([machine.read("D0"), machine.read("Q0"), machine.read("I0")], [5, 0, 1]);
    assert.equal(machine.read("nothing"), 0);
  });

  test("refuses what it does not simulate", () => {
    const image = {
      ...emptyProgram(),
      code: [{ op: Op.end, a: 0, b: 0, c: 0 }],
      blocks: [{ typeKey: 99, version: 1 }],
    };
    assert.throws(() => new Machine(readProgram(writeProgram(image))), RangeError);
  });
});
