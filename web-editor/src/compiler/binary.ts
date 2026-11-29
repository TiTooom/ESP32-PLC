// Writes the program binary that the engine runs (docs/program-format.md).

export const Op = {
  nop: 0x00,
  end: 0x01,
  push: 0x10,
  load: 0x11,
  store: 0x12,
  dup: 0x13,
  drop: 0x14,
  swap: 0x15,
  sel: 0x16,
  and: 0x20,
  or: 0x21,
  xor: 0x22,
  not: 0x23,
  add: 0x30,
  sub: 0x31,
  mul: 0x32,
  div: 0x33,
  mod: 0x34,
  neg: 0x35,
  abs: 0x36,
  min: 0x37,
  max: 0x38,
  eq: 0x40,
  ne: 0x41,
  lt: 0x42,
  le: 0x43,
  gt: 0x44,
  ge: 0x45,
  fadd: 0x50,
  fsub: 0x51,
  fmul: 0x52,
  fdiv: 0x53,
  fneg: 0x55,
  fabs: 0x56,
  fmin: 0x57,
  fmax: 0x58,
  feq: 0x60,
  fne: 0x61,
  flt: 0x62,
  fle: 0x63,
  fgt: 0x64,
  fge: 0x65,
  itof: 0x70,
  ftoi: 0x71,
  itoint: 0x72,
  itobool: 0x73,
  jmp: 0x80,
  jz: 0x81,
  loop: 0x82,
  setPin: 0x90,
  getPin: 0x91,
  call: 0x92,
  scopy: 0xa0,
  seq: 0xa1,
} as const;

export const Area = { i: 0, q: 1, m: 2, iw: 3, qw: 4, d: 5, s: 6 } as const;

export const TypeCode = { bool: 0, int: 1, dint: 2, real: 3, time: 4, string: 5 } as const;

// Limits of the engine.
export const kLimits = {
  bytes: 32768,
  instructions: 4000,
  bits: 256,
  words: 64,
  dataCells: 512,
  strings: 32,
  stringCapacity: 80,
  blocks: 64,
  symbols: 256,
  nameBytes: 47,
  stackDepth: 32,
  loops: 64,
  pins: 16, // of a block
} as const;

export interface Instruction {
  op: number;
  a: number; // 8 bits
  b: number; // 16 bits
  c: number; // signed 32 bits
}

export interface BlockEntry {
  typeKey: number;
  version: number;
  name?: string; // of a component; a standard block has none
  texts?: number[]; // the string variable of each STRING pin
}

export interface StringEntry {
  capacity: number;
  text: string;
}

export interface SymbolEntry {
  name: string;
  area: number;
  type: number;
  access: number; // 0 internal, 1 read, 2 read and write
  index: number;
}

export interface ProgramImage {
  sourceHash: Uint8Array; // 8 bytes
  inputBits: number;
  outputBits: number;
  memoryBits: number;
  inputWords: number;
  outputWords: number;
  retainedBits: number; // the first memory bits
  retainedCells: number; // the first data cells
  code: Instruction[]; // ends with END
  blocks: BlockEntry[];
  strings: StringEntry[];
  data: number[]; // initial value of each data cell
  symbols: SymbolEntry[];
}

export function emptyProgram(): ProgramImage {
  return {
    sourceHash: new Uint8Array(8),
    inputBits: 0,
    outputBits: 0,
    memoryBits: 0,
    inputWords: 0,
    outputWords: 0,
    retainedBits: 0,
    retainedCells: 0,
    code: [],
    blocks: [],
    strings: [],
    data: [],
    symbols: [],
  };
}

const kCrcTable = Uint32Array.from({ length: 256 }, (_, index) => {
  let value = index;
  for (let bit = 0; bit < 8; bit++) value = value & 1 ? (value >>> 1) ^ 0xedb88320 : value >>> 1;
  return value >>> 0;
});

export function crc32(bytes: Uint8Array): number {
  let value = 0xffffffff;
  for (const byte of bytes) value = (value >>> 8) ^ kCrcTable[(value ^ byte) & 0xff]!;
  return (value ^ 0xffffffff) >>> 0;
}

function bounded(value: number, low: number, high: number, what: string): number {
  if (!Number.isInteger(value) || value < low || value > high) {
    throw new RangeError(`${what}: ${value} is not within ${low} and ${high}`);
  }
  return value;
}

// The bytes of a section, little-endian.
class Writer {
  readonly bytes: number[] = [];
  u8(value: number, what: string): void {
    this.bytes.push(bounded(value, 0, 0xff, what));
  }
  u16(value: number, what: string): void {
    bounded(value, 0, 0xffff, what);
    this.bytes.push(value & 0xff, value >>> 8);
  }
  u32(value: number, what: string): void {
    bounded(value, 0, 0xffffffff, what);
    for (let shift = 0; shift < 32; shift += 8) this.bytes.push((value >>> shift) & 0xff);
  }
  i32(value: number, what: string): void {
    this.u32(bounded(value, -0x80000000, 0x7fffffff, what) >>> 0, what);
  }
  // Bytes padded with zeros to a multiple of 4.
  padded(bytes: Uint8Array | number[]): void {
    for (const byte of bytes) this.bytes.push(byte);
    while (this.bytes.length % 4 !== 0) this.bytes.push(0);
  }
}

// A text of the file: its bytes, without a zero.
function textBytes(text: string, low: number, high: number, what: string): Uint8Array {
  const bytes = new TextEncoder().encode(text);
  bounded(bytes.length, low, high, `length of ${what}`);
  if (bytes.includes(0)) throw new RangeError(`${what} holds a zero`);
  return bytes;
}

// Throws RangeError for what the format cannot hold: a compiler checks its limits before,
// and says where they are passed. The meaning of the program is judged by the engine.
export function writeProgram(program: ProgramImage): Uint8Array {
  const counts: [number, number, string][] = [
    [program.inputBits, kLimits.bits, "input bits"],
    [program.outputBits, kLimits.bits, "output bits"],
    [program.memoryBits, kLimits.bits, "memory bits"],
    [program.inputWords, kLimits.words, "input words"],
    [program.outputWords, kLimits.words, "output words"],
    [program.data.length, kLimits.dataCells, "data cells"],
    [program.strings.length, kLimits.strings, "strings"],
    [program.blocks.length, kLimits.blocks, "block instances"],
    [program.symbols.length, kLimits.symbols, "symbols"],
    [program.code.length, kLimits.instructions, "instructions"],
  ];
  bounded(program.code.length, 1, kLimits.instructions, "instructions");
  bounded(program.retainedBits, 0, program.memoryBits, "retained bits");
  bounded(program.retainedCells, 0, program.data.length, "retained cells");
  bounded(program.sourceHash.length, 8, 8, "length of the source hash");

  const body = new Writer();
  for (const { op, a, b, c } of program.code) {
    body.u8(op, "opcode");
    body.u8(a, "operand a");
    body.u16(b, "operand b");
    body.i32(c, "operand c");
  }
  for (const block of program.blocks) {
    const name =
      block.name === undefined
        ? new Uint8Array()
        : textBytes(block.name, 1, kLimits.nameBytes, "component name");
    body.u32(block.typeKey, "block type");
    body.u16(block.version, "block version");
    body.u8(name.length, "name length");
    body.u8(0, "reserved");
    body.padded(name);
    const texts = new Writer();
    for (const text of block.texts ?? []) texts.u16(text, "string of a pin");
    body.padded(texts.bytes);
  }
  for (const { capacity, text } of program.strings) {
    bounded(capacity, 1, kLimits.stringCapacity, "string capacity");
    const bytes = textBytes(text, 0, capacity, "string");
    body.u8(capacity, "string capacity");
    body.u8(bytes.length, "string length");
    body.u16(0, "reserved");
    body.padded(bytes);
  }
  for (const value of program.data) body.i32(value, "initial value");
  for (const symbol of program.symbols) {
    const name = textBytes(symbol.name, 1, kLimits.nameBytes, "symbol name");
    body.u8(symbol.area, "area");
    body.u8(symbol.type, "type");
    body.u8(symbol.access, "access");
    body.u8(name.length, "name length");
    body.u16(symbol.index, "index");
    body.u16(0, "reserved");
    body.padded(name);
  }

  const size = bounded(48 + body.bytes.length, 48, kLimits.bytes, "program size");
  const header = new Writer();
  header.padded([0x45, 0x50, 0x4c, 0x43]); // "EPLC"
  header.u16(1, "format version");
  header.u16(48, "header size");
  header.u32(size, "program size");
  header.u32(0, "check");
  header.padded(program.sourceHash);
  for (const [value, limit, what] of counts) header.u16(bounded(value, 0, limit, what), what);
  header.u16(program.retainedBits, "retained bits");
  header.u16(program.retainedCells, "retained cells");

  const result = new Uint8Array(size);
  result.set(header.bytes);
  result.set(body.bytes, 48);
  // Computed while its own place holds zeros.
  new DataView(result.buffer).setUint32(12, crc32(result), true);
  return result;
}
