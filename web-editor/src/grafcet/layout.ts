// Where the parts of a chart are drawn. A sequence runs downwards along its axis; the ways
// of a choice and the sequences that run together stand side by side, the first one on the
// axis of the sequence.
import type { Action, Part } from "../model/project.ts";
import { pathText } from "../ladder/edit.ts";
import type { ChartNode, ChartPath, ChartTool, Target } from "./edit.ts";

export const kStep = 36; // side of the box of a step
export const kLink = 24; // between two parts, with room for the point of a tool
const kRow = 28; // of an action
const kTransition = 28;
const kJump = 36;
const kRails = 20; // above and below the branches of a structure
const kBetween = 28; // two branches
const kMargin = 16;
const kShown = 40; // characters of a text of the drawing
const kLetter = 7; // about the width of one, in 13 px

export interface ChartBox {
  path: ChartPath;
  node: ChartNode;
  x: number;
  y: number;
  w: number;
  h: number;
  axis: number; // of its sequence
}

export interface Wire {
  x1: number;
  y1: number;
  x2: number;
  y2: number;
}

// The line that opens or closes branches; double for those that run together.
export interface Rail {
  x1: number;
  x2: number;
  y: number;
  double: boolean;
}

export interface ChartDrawing {
  width: number;
  height: number;
  boxes: ChartBox[];
  wires: Wire[];
  rails: Rail[];
  // The link that follows each part, by the text of its path.
  links: Map<string, { x: number; y: number }>;
}

export const cut = (text: string, length = kShown) =>
  text.length > length ? `${text.slice(0, length - 1)}…` : text;

const textWidth = (text: string) => cut(text).length * kLetter + 12;

const words = (text: string) => (text === "" ? "?" : text);

// What an action says in its box.
export function actionText(action: Action): string {
  if (action.kind === "call") {
    const once =
      action.on === undefined ? "" : action.on === "activation" ? "↑ " : "↓ ";
    return `${once}${action.name} : ${action.type}()`;
  }
  const target = words(action.target);
  if (action.kind === "continuous") {
    // No word of any language: the condition stands after a bar.
    return action.when === undefined ? target : `${target}  |  ${words(action.when)}`;
  }
  const value = action.kind === "set" ? 1 : 0;
  return `${action.on === "activation" ? "↑" : "↓"} ${target} := ${value}`;
}

// What a part takes: on the left of its axis, on its right, and downwards.
interface Size {
  left: number;
  right: number;
  height: number;
}

const closed = (parts: Part[]): boolean => {
  const last = parts.at(-1);
  if (last?.kind === "jump") return true;
  return last?.kind === "choice" && last.branches.every(closed);
};

function sizeOf(part: Part): Size {
  switch (part.kind) {
    case "step": {
      const actions = part.actions ?? [];
      const wide = Math.max(0, ...actions.map((action) => textWidth(actionText(action))));
      const right = actions.length === 0 ? 32 : kStep / 2 + 20 + wide + 8;
      const height = Math.max(kStep, actions.length * kRow);
      return { left: 40, right: Math.max(32, right), height };
    }
    case "transition":
      return { left: 40, right: textWidth(words(part.condition)) + 24, height: kTransition };
    case "jump":
      return { left: 40, right: 40, height: kJump };
    default: {
      const sizes = part.branches.map(sequenceSize);
      const axes = axesOf(sizes);
      return {
        left: sizes[0]!.left,
        right: axes.at(-1)! + sizes.at(-1)!.right,
        height: 2 * kRails + Math.max(...sizes.map((size) => size.height)),
      };
    }
  }
}

function sequenceSize(parts: Part[]): Size {
  const sizes = parts.map(sizeOf);
  return {
    left: Math.max(40, ...sizes.map((size) => size.left)),
    right: Math.max(40, ...sizes.map((size) => size.right)),
    // Room is left under the last part for the point of a tool.
    height: sizes.reduce((total, size) => total + size.height + kLink, 0),
  };
}

// The axis of each branch, from that of the first one.
function axesOf(sizes: Size[]): number[] {
  let axis = 0;
  return sizes.map((size, i) => {
    if (i > 0) axis += sizes[i - 1]!.right + kBetween + size.left;
    return axis;
  });
}

export function layout(chart: Part[]): ChartDrawing {
  const drawing: ChartDrawing = {
    width: 0,
    height: 0,
    boxes: [],
    wires: [],
    rails: [],
    links: new Map(),
  };
  const wire = (x1: number, y1: number, x2: number, y2: number) => {
    if (x1 !== x2 || y1 !== y2) drawing.wires.push({ x1, y1, x2, y2 });
  };
  // Draws a sequence from y down; gives where its last part ends.
  const sequence = (parts: Part[], at: ChartPath, axis: number, y: number): number => {
    let top = y;
    let end = y;
    parts.forEach((part, i) => {
      const path = [...at, i];
      if (i > 0) wire(axis, end, axis, top);
      end = top + place(part, path, axis, top);
      drawing.links.set(pathText(path), { x: axis, y: end + kLink / 2 });
      top = end + kLink;
    });
    return end;
  };
  const box = (
    path: ChartPath,
    node: ChartNode,
    axis: number,
    x: number,
    y: number,
    w: number,
    h: number,
  ) => drawing.boxes.push({ path, node, axis, x, y, w, h });

  function place(part: Part, path: ChartPath, axis: number, y: number): number {
    const { height, right } = sizeOf(part);
    switch (part.kind) {
      case "step": {
        box(path, part, axis, axis - kStep / 2, y, kStep, kStep);
        wire(axis, y + kStep, axis, y + height);
        (part.actions ?? []).forEach((action, i) => {
          const x = axis + kStep / 2 + 20;
          const top = y + 4 + i * kRow;
          const width = textWidth(actionText(action));
          box([...path, "actions", i], action, axis, x, top, width, kRow - 4);
        });
        if (part.actions !== undefined && part.actions.length > 0) {
          const joint = axis + kStep / 2 + 10;
          const low = y + 4 + (part.actions.length - 1) * kRow + (kRow - 4) / 2;
          wire(axis + kStep / 2, y + kStep / 2, joint, y + kStep / 2);
          wire(joint, y + (kRow - 4) / 2 + 4, joint, low);
          part.actions.forEach((_, i) => {
            const middle = y + 4 + i * kRow + (kRow - 4) / 2;
            wire(joint, middle, joint + 10, middle);
          });
        }
        break;
      }
      case "transition":
        box(path, part, axis, axis - 20, y, right + 12, height);
        break;
      case "jump":
        box(path, part, axis, axis - 32, y, 64, height);
        break;
      default: {
        const sizes = part.branches.map(sequenceSize);
        const axes = axesOf(sizes).map((offset) => axis + offset);
        const together = part.kind === "parallel";
        const opening = y + kRails / 2;
        const closing = y + height - kRails / 2;
        drawing.rails.push({ x1: axis, x2: axes.at(-1)!, y: opening, double: together });
        box(path, part, axis, axis - 10, y, axes.at(-1)! - axis + 20, kRails - 2);
        wire(axis, y, axis, opening);
        const open: number[] = [];
        part.branches.forEach((branch, i) => {
          const there = axes[i]!;
          wire(there, opening, there, y + kRails);
          const end = sequence(branch, [...path, "branches", i], there, y + kRails);
          if (closed(branch)) return;
          wire(there, end, there, closing);
          open.push(there);
        });
        if (open.length > 0) {
          const x2 = open.at(-1)!;
          drawing.rails.push({ x1: axis, x2, y: closing, double: together });
          wire(axis, closing, axis, y + height);
        }
      }
    }
    return height;
  }

  const size = sequenceSize(chart);
  sequence(chart, ["chart"], kMargin + size.left, kMargin);
  drawing.width = size.left + size.right + 2 * kMargin;
  drawing.height = Math.max(size.height + 2 * kMargin, 80);
  return drawing;
}

export interface ChartZone extends Target {
  at: { x: number; y: number }; // the point shown
}

// Where the points of a tool stand, for the places offered to it.
export function zonesOf(
  drawing: ChartDrawing,
  tool: ChartTool,
  targets: Target[],
): ChartZone[] {
  const boxes = new Map(drawing.boxes.map((box) => [pathText(box.path), box]));
  return targets.map((target) => {
    if (target.path.length === 1) return { ...target, at: { x: drawing.width / 2, y: 40 } };
    if (target.place === "after") {
      return { ...target, at: drawing.links.get(pathText(target.path))! };
    }
    const box = boxes.get(pathText(target.path))!;
    const node = box.node;
    if (node.kind === "choice" || node.kind === "parallel") {
      return { ...target, at: { x: box.x + box.w + 8, y: box.y + box.h / 2 } };
    }
    // An action goes to the right of its step, the rest to its left.
    const x = tool === "action" ? box.axis + 12 : box.axis - 28;
    const y = node.kind === "step" ? box.y + (tool === "action" ? 6 : kStep / 2) : box.y + box.h / 2;
    return { ...target, at: { x, y } };
  });
}
