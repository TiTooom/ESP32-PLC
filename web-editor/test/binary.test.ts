// The program binary written by the editor, run on the engine of the firmware.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import {
  Area,
  Op,
  TypeCode,
  crc32,
  emptyProgram,
  kLimits,
  writeProgram,
} from "../src/compiler/binary.ts";
import type { Instruction, ProgramImage } from "../src/compiler/binary.ts";
import { compilerFound, runOnEngine } from "./engine.ts";

const ins = (op: number, a = 0, b = 0, c = 0): Instruction => ({ op, a, b, c });
const push = (value: number) => ins(Op.push, 0, 0, value);
const load = (area: number, index: number) => ins(Op.load, area, index);
const store = (area: number, index: number) => ins(Op.store, area, index);
const end = ins(Op.end);

function image(changes: Partial<ProgramImage>): ProgramImage {
  return { ...emptyProgram(), ...changes };
}

const realBits = (value: number) => new Int32Array(new Float32Array([value]).buffer)[0]!;

test("CRC-32", () => {
  assert.equal(crc32(new TextEncoder().encode("123456789")), 0xcbf43926);
  assert.equal(crc32(new Uint8Array()), 0);
});

test("the header", () => {
  const bytes = writeProgram(
    image({
      sourceHash: new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8]),
      inputBits: 3,
      outputBits: 4,
      memoryBits: 5,
      inputWords: 6,
      outputWords: 7,
      data: [9, 10],
      retainedBits: 2,
      retainedCells: 1,
      code: [end],
    }),
  );
  const view = new DataView(bytes.buffer);
  assert.equal(new TextDecoder().decode(bytes.subarray(0, 4)), "EPLC");
  assert.equal(view.getUint16(4, true), 1);
  assert.equal(view.getUint16(6, true), 48);
  assert.equal(view.getUint32(8, true), bytes.length);
  const zeroed = bytes.slice();
  zeroed.fill(0, 12, 16);
  assert.equal(view.getUint32(12, true), crc32(zeroed));
  assert.deepEqual([...bytes.subarray(16, 24)], [1, 2, 3, 4, 5, 6, 7, 8]);
  const counts = Array.from({ length: 12 }, (_, i) => view.getUint16(24 + 2 * i, true));
  assert.deepEqual(counts, [3, 4, 5, 6, 7, 2, 0, 0, 0, 1, 2, 1]);
  assert.equal(bytes.length, 48 + 8 + 2 * 4);
});

test("what cannot be written is refused", () => {
  const wrong: Partial<ProgramImage>[] = [
    { code: [] },
    { code: Array(kLimits.instructions + 1).fill(end) },
    { code: [ins(256)] },
    { code: [ins(Op.push, 0, 0, 2 ** 31)] },
    { code: [ins(Op.load, 0, 65536)] },
    { code: [ins(Op.push, 0, 0, 1.5)] },
    { inputBits: kLimits.bits + 1 },
    { outputWords: kLimits.words + 1 },
    { data: Array(kLimits.dataCells + 1).fill(0) },
    { data: [2 ** 31] },
    { sourceHash: new Uint8Array(7) },
    { retainedBits: 1 },
    { retainedCells: 1 },
    { strings: [{ capacity: 0, text: "" }] },
    { strings: [{ capacity: 81, text: "" }] },
    { strings: [{ capacity: 2, text: "abc" }] },
    { strings: [{ capacity: 8, text: "a\0b" }] },
    { strings: Array(kLimits.strings + 1).fill({ capacity: 1, text: "" }) },
    { data: [0], symbols: [{ name: "", area: Area.d, type: TypeCode.dint, access: 0, index: 0 }] },
    {
      data: [0],
      symbols: [{ name: "n".repeat(48), area: Area.d, type: TypeCode.dint, access: 0, index: 0 }],
    },
    { blocks: Array(kLimits.blocks + 1).fill({ typeKey: 1, version: 1 }) },
  ];
  for (const changes of wrong) {
    assert.throws(
      () => writeProgram(image({ code: [end], ...changes })),
      RangeError,
      JSON.stringify(changes).slice(0, 80),
    );
  }
  // The whole file has a limit too.
  assert.throws(() => writeProgram(image({ code: Array(4000).fill(end), data: Array(512).fill(0) })), RangeError);
});

describe("on the engine", { skip: compilerFound ? false : "no C++ compiler found" }, () => {
  test("the smallest program", () => {
    assert.equal(runOnEngine(writeProgram(image({ code: [end] })), [{}]), null);
  });

  test("a damaged program is refused", () => {
    const bytes = writeProgram(image({ code: [end] }));
    bytes[bytes.length - 1]! ^= 1;
    assert.match(runOnEngine(bytes)!, /^refused /);
  });

  test("a self-hold", () => {
    // %Q0 = (%I0 or %Q0) and not %I1
    const bytes = writeProgram(
      image({
        inputBits: 2,
        outputBits: 1,
        code: [
          load(Area.i, 0),
          load(Area.q, 0),
          ins(Op.or),
          load(Area.i, 1),
          ins(Op.not),
          ins(Op.and),
          store(Area.q, 0),
          end,
        ],
      }),
    );
    const refusal = runOnEngine(bytes, [
      { expect: { "%Q0": 0 } },
      { set: { "%I0": 1 }, expect: { "%Q0": 1 } },
      { set: { "%I0": 0 }, expect: { "%Q0": 1 } },
      { set: { "%I1": 1 }, expect: { "%Q0": 0 } },
      { set: { "%I1": 0 }, expect: { "%Q0": 0 } },
    ]);
    assert.equal(refusal, null);
  });

  test("initial values, symbols, words and a timer", () => {
    const bytes = writeProgram(
      image({
        inputBits: 1,
        inputWords: 1,
        memoryBits: 1,
        outputWords: 1,
        data: [50, 0, 100, realBits(1.5)],
        blocks: [{ typeKey: 1, version: 1 }], // TON
        symbols: [
          { name: "Preset", area: Area.d, type: TypeCode.time, access: 0, index: 0 },
          { name: "Elapsed", area: Area.d, type: TypeCode.time, access: 1, index: 1 },
          { name: "Count", area: Area.d, type: TypeCode.dint, access: 2, index: 2 },
          { name: "Ratio", area: Area.d, type: TypeCode.real, access: 0, index: 3 },
          { name: "Done", area: Area.m, type: TypeCode.bool, access: 0, index: 0 },
          { name: "Level", area: Area.iw, type: TypeCode.int, access: 1, index: 0 },
        ],
        code: [
          load(Area.i, 0),
          ins(Op.setPin, 0, 0),
          load(Area.d, 0),
          ins(Op.setPin, 1, 0),
          ins(Op.call, 0, 0),
          ins(Op.getPin, 2, 0),
          store(Area.m, 0),
          ins(Op.getPin, 3, 0),
          store(Area.d, 1),
          load(Area.iw, 0),
          store(Area.qw, 0),
          load(Area.d, 3),
          push(realBits(2)),
          ins(Op.fmul),
          store(Area.d, 3),
          end,
        ],
      }),
    );
    const refusal = runOnEngine(bytes, [
      { set: { Level: -7 }, expect: { Preset: 50, Count: 100, Done: 0, "%QW0": -7, Ratio: 3 } },
      { set: { "%I0": 1 }, expect: { Done: 0, Elapsed: 0, Ratio: 6 } },
      { ms: 20, expect: { Done: 0, Elapsed: 20 } },
      { ms: 30, expect: { Done: 1, Elapsed: 50 } },
      { ms: 30, expect: { Done: 1, Elapsed: 50 } },
      { set: { "%I0": 0 }, expect: { Done: 0, Elapsed: 0 } },
    ]);
    assert.equal(refusal, null);
  });

  test("strings", () => {
    const bytes = writeProgram(
      image({
        memoryBits: 2,
        strings: [
          { capacity: 8, text: "ready" },
          { capacity: 5, text: "ready" },
          { capacity: 3, text: "" },
        ],
        code: [
          ins(Op.seq, 0, 0, 1),
          store(Area.m, 0),
          ins(Op.scopy, 0, 2, 0),
          ins(Op.seq, 0, 0, 2),
          store(Area.m, 1),
          end,
        ],
      }),
    );
    // The third string is too short for the whole word.
    assert.equal(runOnEngine(bytes, [{ expect: { "%M0": 1, "%M1": 0 } }]), null);
  });

  test("a fault stops the program", () => {
    const bytes = writeProgram(
      image({ code: [push(1), push(0), ins(Op.div), ins(Op.drop), end] }),
    );
    assert.equal(runOnEngine(bytes, [{ state: "FAULT" }]), null);
  });

  // Programs of every shape the writer allows are accepted, up to the limits.
  test("the largest sections", () => {
    const names = (count: number) =>
      Array.from({ length: count }, (_, i) => ({
        name: `v${i}`,
        area: Area.m,
        type: TypeCode.bool,
        access: i % 3,
        index: i,
      }));
    const bytes = writeProgram(
      image({
        inputBits: kLimits.bits,
        outputBits: kLimits.bits,
        memoryBits: kLimits.bits,
        inputWords: kLimits.words,
        outputWords: kLimits.words,
        retainedBits: kLimits.bits,
        retainedCells: kLimits.dataCells,
        data: Array.from({ length: kLimits.dataCells }, (_, i) => i - 5),
        strings: Array.from({ length: kLimits.strings }, (_, i) => ({
          capacity: kLimits.stringCapacity,
          text: "x".repeat(i),
        })),
        blocks: Array.from({ length: kLimits.blocks }, (_, i) => ({
          typeKey: 1 + (i % 9),
          version: 1,
        })),
        symbols: names(kLimits.symbols),
        code: [...Array(1000).fill(ins(Op.nop)), end],
      }),
    );
    assert.equal(runOnEngine(bytes, [{ expect: { "%D0": -5, "%D511": 506 } }]), null);
  });
});
