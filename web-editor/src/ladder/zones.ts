// Where a tool may be put on the drawing of a network: before or after an element or a
// group, below an element to make a branch, on a coil, or under the last one.
import { pathText } from "./edit.ts";
import type { Path } from "./edit.ts";
import { kGap, kRow } from "./layout.ts";
import type { Drawing } from "./layout.ts";

export const kSpare = kRow / 2; // room under a drawing, to offer places below it

export type Place =
  | "before"
  | "after"
  | "parallel" // a branch around the element
  | "replace" // an empty wire
  | "condition" // of one output alone
  | "retype" // the coil itself
  | "newOutput";

export interface Zone {
  path: Path;
  place: Place;
  x: number;
  y: number;
  w: number;
  h: number;
  at: { x: number; y: number }; // the point shown, where the element would go
}

// outputs: the places of an output tool, else those of an element.
export function zonesOf(drawing: Drawing, outputs: boolean): Zone[] {
  const zones: Zone[] = [];
  // at: across the zone, from 0 (left) to 1 (right).
  const offer = (
    path: Path,
    place: Place,
    x: number,
    y: number,
    w: number,
    h: number,
    at = 0.5,
  ) => {
    // On the wire of a line, else in the middle.
    const height = h < kRow ? h / 2 : kRow / 2;
    zones.push({ path, place, x, y, w, h, at: { x: x + at * w, y: y + height } });
  };
  const coils = drawing.boxes.filter((box) => box.kind === "coil");
  const several = coils.length > 1;
  const bus = drawing.logicWidth + kGap; // the vertical wire of the outputs
  // What is drawn of the condition of the output with this number.
  const conditionOf = (output: number) =>
    drawing.boxes.filter(
      (box) => box.path[0] === "outputs" && box.path[1] === output && box.path.length > 2,
    );

  if (outputs) {
    for (const { path, x, y, w, h } of coils) offer(path, "retype", x, y, w, h);
    const last = coils[coils.length - 1]!;
    const below = [last, ...conditionOf(coils.length - 1)].map((box) => box.y + box.h);
    offer(last.path, "newOutput", last.x, Math.max(...below), last.w, kSpare);
    return zones;
  }

  for (const box of drawing.boxes) {
    const { path, x, y, w, h } = box;
    if (box.kind === "coil") {
      // With several outputs, the wire before a coil is its own: it puts on its condition.
      const own = conditionOf(path[1] as number).map((found) => found.x + found.w);
      const group = drawing.groups.filter(
        (found) => found.path[0] === "outputs" && found.path[1] === path[1],
      );
      const from = several
        ? Math.max(bus, ...own, ...group.map((found) => found.x + found.w))
        : x;
      const width = x + w / 2 - from;
      offer(path, "condition", from, y, width, h, (x - from) / width);
    }
    else if (box.kind === "wire") offer(path, "replace", x, y, w, h);
    else {
      offer(path, "before", x, y, w / 2, h, 0);
      offer(path, "after", x + w / 2, y, w / 2, h, 1);
      const free = !drawing.boxes.some(
        (other) =>
          other.x < x + w &&
          x < other.x + other.w &&
          other.y < y + h + kSpare &&
          y + h < other.y + other.h,
      );
      if (free) offer(path, "parallel", x, y + h, w, kSpare);
    }
  }
  // On each side of a parallel, between its vertical wire and what comes next. Within a
  // line, the neighbour already offers that place.
  const drawn = [...drawing.boxes, ...drawing.groups].map((found) => pathText(found.path));
  for (const group of drawing.groups) {
    if (group.kind !== "parallel") continue;
    const index = group.path[group.path.length - 1];
    const item = group.path[group.path.length - 2] === "items" && typeof index === "number";
    const next = item ? pathText([...group.path.slice(0, -1), index + 1]) : "";
    if (!item || index === 0) offer(group.path, "before", group.x, group.y, kGap, kRow, 0);
    if (!item || !drawn.includes(next)) {
      offer(group.path, "after", group.x + group.w - kGap, group.y, kGap, kRow, 1);
    }
  }
  // The free wire between the logic and the outputs puts after the whole logic.
  const limit = several ? bus : drawing.reach;
  const end = zones.find(
    (zone) => zone.path.length === 1 && (zone.place === "after" || zone.place === "replace"),
  );
  if (end === undefined) {
    const from = drawing.logicWidth;
    offer(["logic"], "after", from, 0, limit - from, kRow, several ? 0 : 0.5);
  } else {
    const shown = end.at.x;
    end.w = limit - end.x;
    end.h = kRow;
    end.at = { x: Math.min(shown, limit), y: end.at.y };
  }
  return zones;
}
