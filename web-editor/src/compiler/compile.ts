// From the source of a project to the binary that the board runs.
import { kMaxErrors, parseAddress } from "../model/project.ts";
import type { Element, Network, Part, Project, Variable } from "../model/project.ts";
import { checkProject, checkShape } from "../model/project_check.ts";
import type { ErrorCode, ProjectError } from "../model/project_check.ts";
import { Assembler } from "./assembler.ts";
import { Op, TypeCode, emptyProgram, kLimits, writeProgram } from "./binary.ts";
import type { ProgramImage } from "./binary.ts";
import { Boxes, describeBox } from "./boxes.ts";
import { isCatalog, kStandardBlocks } from "./catalog.ts";
import type { BlockType } from "./catalog.ts";
import { ChartCode, flatten } from "./grafcet.ts";
import { LadderCode } from "./ladder.ts";
import { Names, kAreas } from "./operands.ts";
import type { Instance, Stored } from "./operands.ts";

// The points of the board, to refuse those it does not have.
export interface BoardPoints {
  inputs: number;
  outputs: number;
  inputWords?: number; // analog, none by default
  outputWords?: number;
}

export interface CompileOptions {
  board?: BoardPoints; // when given, the program may only use its points
  blocks?: BlockType[]; // the catalog of the board; the standard blocks without it
}

// Where a variable or a step lives in the memory of the program.
export interface VariablePlace {
  area: Stored["area"];
  index: number;
}

export interface CompileResult {
  binary: Uint8Array | null; // null with any error
  errors: ProjectError[];
  // By the name of a variable, or X and the number of a step, for the live view.
  places: Map<string, VariablePlace>;
  // By the name of each instance of a code box, in lower case: the cell of each of its
  // pins and memory values.
  instances: Map<string, Record<string, VariablePlace>>;
}

const kAccess = { internal: 0, read: 1, readwrite: 2 };

// FNV-1a on 64 bits: tells two sources apart. It protects nothing, and needs none of the
// browser cryptography, which a page served without TLS does not have.
function fingerprint(text: string): Uint8Array {
  let hash = 0xcbf29ce484222325n;
  for (const byte of new TextEncoder().encode(text)) {
    hash = BigInt.asUintN(64, (hash ^ BigInt(byte)) * 0x100000001b3n);
  }
  return Uint8Array.from({ length: 8 }, (_, i) => Number((hash >> BigInt(8 * i)) & 0xffn));
}

// A variable with an address is a point of the board. Without one, a boolean takes a
// memory bit, unless it starts true: only data cells have initial values. The retained
// ones come first in each area, as the format wants.
function place(project: Project, image: ProgramImage): Map<string, VariablePlace> {
  const places = new Map<string, VariablePlace>();
  const inData = (variable: Variable) =>
    variable.type !== "BOOL" || variable.initial === true;
  const ordered = [...project.variables].sort(
    (a, b) => Number(b.retain === true) - Number(a.retain === true),
  );
  for (const variable of ordered) {
    let at: VariablePlace;
    if (variable.address !== undefined) {
      const point = parseAddress(variable.address)!;
      at = { area: point.area, index: point.index };
    } else if (inData(variable)) {
      at = { area: "D", index: image.data.length };
      image.data.push(initialCell(variable));
      if (variable.retain === true) image.retainedCells++;
    } else {
      at = { area: "M", index: image.memoryBits++ };
      if (variable.retain === true) image.retainedBits++;
    }
    places.set(variable.name, at);
  }
  for (const variable of project.variables) {
    const at = places.get(variable.name)!;
    image.symbols.push({
      name: variable.name,
      area: kAreas[at.area],
      type: TypeCode[variable.type.toLowerCase() as Lowercase<Variable["type"]>],
      access: kAccess[variable.access ?? "internal"],
      index: at.index,
    });
  }
  return places;
}

// The 32 bits a data cell starts with; a REAL is given by its bits.
function initialCell(variable: Variable): number {
  const value = Number(variable.initial ?? 0);
  if (variable.type !== "REAL") return value;
  return new Int32Array(new Float32Array([value]).buffer)[0]!;
}

// A data cell for each step of every chart, in the order of the programs.
function placeSteps(project: Project, image: ProgramImage): Map<number, number> {
  const cells = new Map<number, number>();
  for (const program of project.programs) {
    if (program.language !== "grafcet") continue;
    for (const { step } of flatten(program.chart).steps) {
      cells.set(step.number, image.data.push(0) - 1);
    }
  }
  return cells;
}

// Counts the points the program reaches, and reports those the board does not have.
class Points {
  private readonly image: ProgramImage;
  private readonly board: BoardPoints | undefined;

  constructor(image: ProgramImage, board: BoardPoints | undefined) {
    this.image = image;
    this.board = board;
  }

  // False for a point that the board does not have.
  take(area: VariablePlace["area"], index: number): boolean {
    const image = this.image;
    if (area === "I") image.inputBits = Math.max(image.inputBits, index + 1);
    if (area === "Q") image.outputBits = Math.max(image.outputBits, index + 1);
    if (area === "IW") image.inputWords = Math.max(image.inputWords, index + 1);
    if (area === "QW") image.outputWords = Math.max(image.outputWords, index + 1);
    const board = this.board;
    if (board === undefined) return true;
    if (area === "I") return index < board.inputs;
    if (area === "Q") return index < board.outputs;
    if (area === "IW") return index < (board.inputWords ?? 0);
    if (area === "QW") return index < (board.outputWords ?? 0);
    return true;
  }
}

// Numbers the block instances in the order of the program, so that a pin may be read
// before its block comes.
function instancesOf(
  project: Project,
  catalog: BlockType[],
  boxes: Boxes,
  image: ProgramImage,
  fail: (code: ErrorCode, at: string, program: string, network?: number) => void,
): Map<string, Instance> {
  const instances = new Map<string, Instance>();
  // True if the type is that of a code box, whose instance is then noted.
  const boxed = (type: string, name: string): boolean => {
    const box = boxes.find(type);
    if (box === undefined) return false;
    const cells = boxes.instance(box);
    instances.set(name.toLowerCase(), { index: 0, block: describeBox(box), cells });
    return true;
  };
  for (const program of project.programs) {
    if (program.language === "grafcet") {
      for (const { step, at } of flatten(program.chart).steps) {
        step.actions?.forEach((action, i) => {
          if (action.kind !== "call" || boxed(action.type, action.name)) return;
          fail("unknownBlock", `${at}.actions[${i}].type`, program.name);
        });
      }
      continue;
    }
    program.networks.forEach((network, i) => {
      for (const [element, at] of elementsOf(network)) {
        if (element.kind !== "block") continue;
        if (boxed(element.type, element.name)) continue;
        const block = catalog.find((type) => type.type === element.type);
        if (block === undefined) {
          fail("unknownBlock", `${at}.type`, program.name, i);
        } else if (block.instance !== undefined) {
          // Components of the board are not compiled yet.
          fail("notSupported", `${at}.type`, program.name, i);
        } else if (image.blocks.length >= kLimits.blocks) {
          if (instances.size === kLimits.blocks) fail("tooLarge", at, program.name, i);
          instances.set(element.name.toLowerCase(), { index: 0, block });
        } else {
          const index = image.blocks.length;
          instances.set(element.name.toLowerCase(), { index, block });
          image.blocks.push({ typeKey: block.key, version: block.version });
        }
      }
    });
  }
  return instances;
}

// Every element of a network with its path, in the order of the program.
function elementsOf(network: Network): [Element, string][] {
  const found: [Element, string][] = [];
  const walk = (element: Element, at: string) => {
    found.push([element, at]);
    if (element.kind === "series") {
      element.items.forEach((item, i) => walk(item, `${at}.items[${i}]`));
    } else if (element.kind === "parallel") {
      element.branches.forEach((branch, i) => walk(branch, `${at}.branches[${i}]`));
    }
  };
  walk(network.logic, "logic");
  network.outputs.forEach((output, i) => {
    if (output.when !== undefined) walk(output.when, `outputs[${i}].when`);
  });
  return found;
}

// The errors in the code of the boxes of a project that is not whole.
function codeErrors(source: unknown): ProjectError[] {
  if (checkShape(source).length > 0) return [];
  const boxes = (source as Project).boxes ?? [];
  return new Boxes(boxes, new Assembler(), []).judge();
}

export function compile(source: unknown, options: CompileOptions = {}): CompileResult {
  const checked = checkProject(source);
  const project = checked.project;
  if (project === null) {
    // The code of the boxes is judged all the same: it is written apart from the rest.
    const errors = [...checked.errors, ...codeErrors(source)].slice(0, kMaxErrors);
    return { binary: null, errors, places: new Map(), instances: new Map() };
  }
  const errors: ProjectError[] = [];
  const fail = (code: ErrorCode, at: string, program?: string, network?: number) => {
    if (errors.length >= kMaxErrors) return;
    const error: ProjectError = { code, at };
    if (program !== undefined) error.program = program;
    if (network !== undefined) error.network = network;
    errors.push(error);
  };

  const image = emptyProgram();
  image.sourceHash = fingerprint(JSON.stringify(project));
  const places = place(project, image);
  const points = new Points(image, options.board);
  project.variables.forEach((variable, i) => {
    const at = places.get(variable.name)!;
    if (!points.take(at.area, at.index)) fail("noSuchPoint", `variables[${i}].address`);
  });

  // The names of a project ignore the case of letters.
  const variables = new Map<string, Stored>(
    project.variables.map((v) => [v.name.toLowerCase(), { type: v.type, ...places.get(v.name)! }]),
  );
  const catalog: unknown = options.blocks === undefined ? kStandardBlocks : options.blocks;
  if (!isCatalog(catalog)) {
    const errors: ProjectError[] = [{ code: "badCatalog", at: "" }];
    return { binary: null, errors, places, instances: new Map() };
  }
  const out = new Assembler();
  const boxes = new Boxes(project.boxes ?? [], out, image.data);
  const steps = placeSteps(project, image);
  for (const [number, index] of steps) {
    places.set(`X${number}`, { area: "D", index });
    variables.set(`x${number}`, { type: "BOOL", area: "D", index, readOnly: true });
  }
  const instances = instancesOf(project, catalog, boxes, image, fail);
  const boxPlaces = new Map(
    [...instances].flatMap(([name, { cells }]) =>
      cells === undefined ? [] : [[name, boxes.places(cells)] as const],
    ),
  );
  const missing = new Set<string>(); // addresses of the network that the board lacks
  const names = new Names(variables, instances, (stored, operand) => {
    if (!points.take(stored.area, stored.index)) missing.add(operand);
  });
  const run = (instance: Instance) => boxes.run(instance);
  const ladder = new LadderCode(out, names, image.memoryBits, run);
  const charts = new ChartCode({
    out,
    names,
    image,
    catalog,
    steps,
    run,
    lacking() {
      const lacked = missing.size > 0;
      missing.clear();
      return lacked;
    },
  });

  let full = false;
  // After each part of a program: true once it no longer fits.
  const overflows = () =>
    image.memoryBits + ladder.keptBits > kLimits.bits ||
    image.data.length > kLimits.dataCells ||
    image.blocks.length > kLimits.blocks ||
    // One instruction is kept for the end.
    out.code.length >= kLimits.instructions;
  const chart = (parts: Part[], program: string) => {
    if (full) return;
    charts.chart(parts, (what, at) => fail(what, at, program));
    if (overflows()) {
      full = true;
      fail("tooLarge", "chart", program);
    }
  };
  for (const program of project.programs) {
    if (program.language === "grafcet") {
      chart(program.chart, program.name);
      continue;
    }
    program.networks.forEach((network, i) => {
      if (full) return;
      ladder.network(network, (what, at) => fail(what, at, program.name, i));
      for (const operand of missing) {
        for (const at of pathsOf(network, operand)) fail("noSuchPoint", at, program.name, i);
      }
      missing.clear();
      if (overflows()) {
        full = true;
        fail("tooLarge", "logic", program.name, i);
      }
    });
  }
  out.emit(Op.end, 0);
  image.code = out.code;
  image.memoryBits += ladder.keptBits;
  for (const error of boxes.judge()) {
    if (errors.length < kMaxErrors) errors.push(error);
  }

  if (errors.length === 0) {
    try {
      return { binary: writeProgram(image), errors, places, instances: boxPlaces };
    } catch (error) {
      if (!(error instanceof RangeError)) throw error;
      fail("tooLarge", "");
    }
  }
  return { binary: null, errors, places, instances: boxPlaces };
}

// Where a network uses an operand.
function pathsOf(value: unknown, operand: string, at = ""): string[] {
  if (value === operand) return [at];
  if (typeof value !== "object" || value === null) return [];
  return Object.entries(value).flatMap(([key, child]) => {
    const path = Array.isArray(value) ? `${at}[${key}]` : at === "" ? key : `${at}.${key}`;
    return pathsOf(child, operand, path);
  });
}
