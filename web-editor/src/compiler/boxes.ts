// The code boxes of a project: what the rest of the compiler sees of them, and the code of
// their instances, written in place of each call.
import { kLoopLimit } from "../model/project.ts";
import type { CodeBox } from "../model/project.ts";
import type { ProjectError } from "../model/project_check.ts";
import { Assembler } from "./assembler.ts";
import { Area, Op, kLimits } from "./binary.ts";
import { writeBox } from "./box_code.ts";
import type { Held } from "./box_code.ts";
import { isSyntaxFault, readCode } from "./box_language.ts";
import type { BoxType, Statement } from "./box_language.ts";
import type { BlockType } from "./catalog.ts";
import type { Instance } from "./operands.ts";

// The values of a box that are not wired: what it keeps.
const kept = (box: CodeBox) => box.pins.filter((pin) => pin.direction === "memory");
const wired = (box: CodeBox) => box.pins.filter((pin) => pin.direction !== "memory");

// A box as the catalog lists a block.
export function describeBox(box: CodeBox): BlockType {
  const pins = wired(box).map(({ name, type, direction }) => ({
    name,
    type,
    direction: direction as "in" | "out",
  }));
  return {
    key: 0,
    version: 0,
    type: box.name,
    pins,
    ...(box.kind === "action" ? { action: true } : {}),
  };
}

// Turns and statements written for one compilation, at most.
const kMaxWork = 50000;

const realBits = (value: number) => new Int32Array(new Float32Array([value]).buffer)[0]!;

export interface BoxCells {
  cells: number[]; // of the wired pins, in their order
  memory: number[]; // of what the box keeps
}

export class Boxes {
  private readonly boxes: Map<string, CodeBox>; // by name in lower case
  private readonly trees = new Map<CodeBox, Statement[] | null>();
  // What each instance owns, by the cells of its pins.
  private readonly owned = new Map<number[], { box: CodeBox; memory: number[] }>();
  private readonly out: Assembler;
  private readonly data: number[]; // the initial value of each data cell
  private readonly errors: ProjectError[] = [];
  private readonly said = new Set<string>();
  private readonly written = new Set<CodeBox>();
  private work = 0;
  private loops = 0; // that go back as the program runs

  constructor(boxes: CodeBox[], out: Assembler, data: number[]) {
    this.boxes = new Map(boxes.map((box) => [box.name.toLowerCase(), box]));
    this.out = out;
    this.data = data;
  }

  find(type: string): CodeBox | undefined {
    return this.boxes.get(type.toLowerCase());
  }

  // The data cells of a new instance.
  instance(box: CodeBox): number[] {
    const cells = wired(box).map(() => this.data.push(0) - 1);
    const memory = kept(box).map((pin) => {
      const value = Number(pin.initial ?? 0);
      return this.data.push(pin.type === "REAL" ? realBits(value) : value) - 1;
    });
    this.owned.set(cells, { box, memory });
    return cells;
  }

  // The data cell of each pin and memory value of an instance, by pin name.
  places(cells: number[]): Record<string, { area: "D"; index: number }> {
    const { box, memory } = this.owned.get(cells)!;
    const held = [
      ...wired(box).map((pin, i): [string, number] => [pin.name, cells[i]!]),
      ...kept(box).map((pin, i): [string, number] => [pin.name, memory[i]!]),
    ];
    return Object.fromEntries(
      held.map(([name, index]) => [name, { area: "D" as const, index }]),
    );
  }

  // Writes the code of an instance, whose inputs are already in their cells.
  run({ cells }: Instance): void {
    const { box, memory } = this.owned.get(cells!)!;
    this.write(box, cells!, memory, this.out);
  }

  // Boxes that no program uses are judged too. Gives every error of their code.
  judge(): ProjectError[] {
    for (const box of this.boxes.values()) {
      if (this.written.has(box)) continue;
      // Into code and cells that are thrown away.
      const cells = this.data.length;
      const values = box.pins.map(() => this.data.push(0) - 1);
      const wires = values.filter((_, i) => box.pins[i]!.direction !== "memory");
      const memory = values.filter((_, i) => box.pins[i]!.direction === "memory");
      this.ordered(box, wires, memory, new Assembler(), true);
      this.data.length = cells;
    }
    return this.errors;
  }

  private write(box: CodeBox, cells: number[], memory: number[], out: Assembler): void {
    this.written.add(box);
    this.ordered(box, cells, memory, out);
  }

  private tree(box: CodeBox): Statement[] | null {
    let tree = this.trees.get(box);
    if (tree === undefined) {
      const read = readCode(box.code);
      if (isSyntaxFault(read)) {
        this.report(box, read.code, read, read.found);
        tree = null;
      } else tree = read;
      this.trees.set(box, tree);
    }
    return tree;
  }

  private ordered(
    box: CodeBox,
    cells: number[],
    memory: number[],
    out: Assembler,
    judging = false,
  ): void {
    const tree = this.tree(box);
    if (tree === null) return;
    const pins = new Map<string, Held>();
    const places = [...cells];
    const stores = [...memory];
    for (const pin of box.pins) {
      const cell = (pin.direction === "memory" ? stores : places).shift()!;
      pins.set(pin.name.toLowerCase(), {
        type: pin.type.toLowerCase() as BoxType,
        direction: pin.direction,
        cell,
      });
    }
    // A function has no memory: its outputs start from zero at each run.
    if (box.kind === "function") {
      for (const held of pins.values()) {
        if (held.direction !== "out") continue;
        out.push(0);
        out.emit(Op.store, -1, Area.d, held.cell);
      }
    }
    // The stack under a call is that of the network or the chart.
    const before = out.measure();
    writeBox(tree, {
      out,
      pins,
      allocate: () => this.data.push(0) - 1,
      report: (code, at, detail) => this.report(box, code, at, detail),
      work: () => judging || ++this.work <= kMaxWork,
      limit: box.loopLimit ?? kLoopLimit,
      counter: () => (this.loops < kLimits.loops ? this.loops++ : null),
      judging,
    });
    // What is measured around the call counts the box too.
    out.reach(Math.max(before, out.measure()));
  }

  // The same error of a box is said once, whatever its instances and turns.
  private report(
    box: CodeBox,
    code: ProjectError["code"],
    at: { line: number; column: number },
    detail?: string,
  ): void {
    const key = `${box.name} ${code} ${at.line} ${at.column}`;
    if (this.said.has(key)) return;
    this.said.add(key);
    const { line, column } = at;
    const error: ProjectError = { code, at: "code", box: box.name, line, column };
    if (detail !== undefined && detail !== "") error.detail = detail;
    this.errors.push(error);
  }
}
