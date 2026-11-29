// Reads a program binary back (docs/program-format.md), so that the simulator runs the very
// bytes that the board would get.
import type { Instruction } from "../compiler/binary.ts";

export interface Loaded {
  code: Instruction[];
  blocks: { typeKey: number; version: number }[]; // blocks of the engine only
  data: number[]; // the initial value of each data cell
  inputBits: number;
  outputBits: number;
}

const kHeader = 48;

// Throws for what the simulator cannot run: components and texts, which the compiler does
// not write yet.
export function readProgram(bytes: Uint8Array): Loaded {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const count = (offset: number) => view.getUint16(offset, true);
  if (count(36) !== 0) throw new RangeError("texts are not simulated");
  let at = kHeader;
  const code: Instruction[] = [];
  for (let i = count(42); i > 0; i--, at += 8) {
    code.push({
      op: view.getUint8(at),
      a: view.getUint8(at + 1),
      b: view.getUint16(at + 2, true),
      c: view.getInt32(at + 4, true),
    });
  }
  const blocks: Loaded["blocks"] = [];
  for (let i = count(38); i > 0; i--, at += 8) {
    if (view.getUint8(at + 6) !== 0) throw new RangeError("components are not simulated");
    blocks.push({ typeKey: view.getUint32(at, true), version: view.getUint16(at + 4, true) });
  }
  const data: number[] = [];
  for (let i = count(34); i > 0; i--, at += 4) data.push(view.getInt32(at, true));
  return { code, blocks, data, inputBits: count(24), outputBits: count(26) };
}
