// Where each part of a network is drawn: boxes for its elements and coils, and the wires
// between them, between a left and a right rail. No drawing here.
import type { Element, Network } from "../model/project.ts";
import type { Node, Path } from "./edit.ts";

export const kRow = 64; // height of a line; its wire runs in the middle
export const kGap = 12; // between a vertical wire and what it joins
const kPinLine = 18; // of a named pin of a block
const kWidths = { contact: 120, compare: 140, block: 176, wire: 120, coil: 120 };

export interface Box {
  path: Path;
  kind: keyof typeof kWidths;
  node: Node;
  x: number;
  y: number;
  w: number;
  h: number;
  line: number; // the height at which it is wired, on both sides
}

// A straight wire, from left to right or from top to bottom.
export interface Wire {
  x1: number;
  y1: number;
  x2: number;
  y2: number;
}

// The room a series or a parallel takes, to show it selected.
export interface Group {
  kind: "series" | "parallel";
  path: Path;
  x: number;
  y: number;
  w: number;
  h: number;
}

export interface Drawing {
  width: number;
  height: number;
  logicWidth: number;
  reach: number; // where the free wire after the logic ends, on the first line
  boxes: Box[];
  wires: Wire[];
  groups: Group[];
}

interface Size {
  w: number;
  h: number;
}

const isWire = (element: Element) => element.kind === "series" && element.items.length === 0;

function size(element: Element): Size {
  if (isWire(element)) return { w: kWidths.wire, h: kRow };
  switch (element.kind) {
    case "series": {
      const sizes = element.items.map(size);
      return {
        w: sizes.reduce((sum, item) => sum + item.w, 0),
        h: Math.max(...sizes.map((item) => item.h)),
      };
    }
    case "parallel": {
      const sizes = element.branches.map(size);
      return {
        w: Math.max(...sizes.map((branch) => branch.w)) + 2 * kGap,
        h: sizes.reduce((sum, branch) => sum + branch.h, 0),
      };
    }
    case "block": {
      const pins = Object.keys(element.pins).length;
      return { w: kWidths.block, h: Math.max(kRow, kRow + (pins - 1) * kPinLine) };
    }
    default:
      return { w: kWidths[element.kind], h: kRow };
  }
}

const lineOf = (top: number) => top + kRow / 2;

function wire(drawing: Drawing, x1: number, y1: number, x2: number, y2: number): void {
  if (x1 !== x2 || y1 !== y2) drawing.wires.push({ x1, y1, x2, y2 });
}

function place(drawing: Drawing, element: Element, path: Path, x: number, y: number): void {
  const { w, h } = size(element);
  const line = lineOf(y);
  if (isWire(element)) {
    drawing.boxes.push({ path, kind: "wire", node: element, x, y, w, h, line });
    return;
  }
  switch (element.kind) {
    case "series": {
      let left = x;
      element.items.forEach((item, i) => {
        place(drawing, item, [...path, "items", i], left, y);
        left += size(item).w;
      });
      drawing.groups.push({ kind: "series", path, x, y, w, h });
      break;
    }
    case "parallel": {
      const left = x + kGap;
      const right = x + w - kGap;
      let top = y;
      let last = line;
      element.branches.forEach((branch, i) => {
        const taken = size(branch);
        place(drawing, branch, [...path, "branches", i], left, top);
        last = lineOf(top);
        wire(drawing, left + taken.w, last, right, last);
        top += taken.h;
      });
      wire(drawing, x, line, left, line);
      wire(drawing, right, line, x + w, line);
      wire(drawing, left, line, left, last);
      wire(drawing, right, line, right, last);
      drawing.groups.push({ kind: "parallel", path, x, y, w, h });
      break;
    }
    default:
      drawing.boxes.push({ path, kind: element.kind, node: element, x, y, w, h, line });
  }
}

// minWidth: the coils move right to reach it.
export function layout(network: Network, minWidth = 0): Drawing {
  const logic = size(network.logic);
  const drawing: Drawing = {
    width: 0,
    height: 0,
    logicWidth: logic.w,
    reach: 0,
    boxes: [],
    wires: [],
    groups: [],
  };
  place(drawing, network.logic, ["logic"], 0, 0);

  // The outputs hang from a vertical wire after the logic, each with its condition.
  const bus = logic.w + kGap;
  const conditions = network.outputs.map((output) =>
    output.when === undefined ? 0 : size(output.when).w,
  );
  const coil = Math.max(bus + Math.max(0, ...conditions), minWidth - kWidths.coil);
  drawing.reach = network.outputs[0]!.when === undefined ? coil : bus;
  wire(drawing, logic.w, lineOf(0), bus, lineOf(0));
  let top = 0;
  let last = lineOf(0);
  network.outputs.forEach((output, i) => {
    let height = kRow;
    last = lineOf(top);
    if (output.when !== undefined) {
      place(drawing, output.when, ["outputs", i, "when"], bus, top);
      height = size(output.when).h;
    }
    wire(drawing, bus + conditions[i]!, last, coil, last);
    drawing.boxes.push({
      path: ["outputs", i],
      kind: "coil",
      node: output,
      x: coil,
      y: top,
      w: kWidths.coil,
      h: kRow,
      line: last,
    });
    // A condition keeps room under it for a branch, apart from the next output.
    const branch = output.when !== undefined && i < network.outputs.length - 1;
    top += height + (branch ? kRow / 2 : 0);
  });
  wire(drawing, bus, lineOf(0), bus, last);

  drawing.width = coil + kWidths.coil;
  drawing.height = Math.max(logic.h, top);
  wire(drawing, 0, 0, 0, drawing.height);
  wire(drawing, drawing.width, 0, drawing.width, drawing.height);
  return drawing;
}
