// A network as a drawing: its wires, and one symbol for each element and coil.
import type { Block, Coil, Compare, Contact, Operand } from "../model/project.ts";
import { svg } from "./dom.ts";
import { pathText } from "./edit.ts";
import type { Path } from "./edit.ts";
import { kRow } from "./layout.ts";
import type { Box, Drawing } from "./layout.ts";

const kMargin = 4; // around the drawing, so that outlines are whole
const kShown = 15; // characters of a name in the room of a contact

export interface Marks {
  selected(path: Path): boolean;
  wrong(path: Path): boolean; // an error is on this box
  address(operand: string): string; // of the variable it names, or ""
  pick(path: Path, range: boolean): void;
}

const words = (operand: Operand) =>
  typeof operand === "boolean"
    ? String(operand).toUpperCase()
    : operand === ""
      ? "?"
      : String(operand);

const cut = (text: string, length = kShown) =>
  text.length > length ? `${text.slice(0, length - 1)}…` : text;

const line = (x1: number, y1: number, x2: number, y2: number, kind = "wire") =>
  svg("line", { x1, y1, x2, y2, class: kind });

const label = (x: number, y: number, text: string, kind = "name") =>
  svg("text", { x, y, class: kind, "text-anchor": "middle" }, text);

function frame(x: number, y: number, width: number, height: number, kind: string): SVGElement {
  return svg("rect", { x, y, width, height, class: kind, rx: 4 });
}

function symbol(box: Box, marks: Marks): SVGElement[] {
  const { x, w, line: at } = box;
  const middle = x + w / 2;
  const right = x + w;
  // The two wires of a symbol that takes this room around the middle.
  const leads = (half: number) => [
    line(x, at, middle - half, at),
    line(middle + half, at, right, at),
  ];
  const named = (operand: string) => {
    const address = marks.address(operand);
    return [
      label(middle, at - 17, cut(words(operand))),
      ...(address === "" ? [] : [label(middle, at + 27, address, "address")]),
    ];
  };

  switch (box.kind) {
    case "wire":
      return [line(x, at, right, at)];
    case "contact": {
      const { operand, negated } = box.node as Contact;
      return [
        ...leads(8),
        line(middle - 8, at - 11, middle - 8, at + 11, "symbol"),
        line(middle + 8, at - 11, middle + 8, at + 11, "symbol"),
        ...(negated ? [line(middle - 6, at + 9, middle + 6, at - 9, "symbol")] : []),
        ...named(operand),
      ];
    }
    case "coil": {
      const { target, kind, negated } = box.node as Coil;
      const mark = kind === "set" ? "S" : kind === "reset" ? "R" : negated ? "/" : "";
      return [
        ...leads(14),
        svg("path", {
          class: "symbol",
          d:
            `M ${middle - 8} ${at - 12} Q ${middle - 20} ${at} ${middle - 8} ${at + 12} ` +
            `M ${middle + 8} ${at - 12} Q ${middle + 20} ${at} ${middle + 8} ${at + 12}`,
        }),
        label(middle, at + 4, mark, "mark"),
        ...named(target),
      ];
    }
    case "compare": {
      const { left, op, right: other } = box.node as Compare;
      const half = w / 2 - 12;
      return [
        ...leads(half),
        frame(middle - half, at - 15, 2 * half, 30, "symbol"),
        label(middle, at + 4, `${cut(words(left), 6)} ${op} ${cut(words(other), 6)}`),
      ];
    }
    default: {
      const block = box.node as Block;
      const half = w / 2 - 14;
      const pins = Object.entries(block.pins);
      return [
        ...leads(half),
        frame(middle - half, at - 12, 2 * half, box.h - kRow / 2 + 8, "symbol"),
        label(middle, at - 17, cut(block.name, 20)),
        label(middle, at + 4, cut(block.type, 20), "type"),
        ...pins.map(([pin, operand], i) =>
          label(middle, at + 22 + 18 * i, cut(`${pin}: ${words(operand)}`, 20), "address"),
        ),
      ];
    }
  }
}

function describe(box: Box): string {
  const node = box.node;
  if (node.kind === "contact") return `contact ${words(node.operand)}`;
  if (node.kind === "block") return `${node.type} ${node.name}`;
  if (node.kind === "compare") return `${words(node.left)} ${node.op} ${words(node.right)}`;
  if (node.kind === "series" || node.kind === "parallel") return "wire";
  return `${node.kind} ${words(node.target)}`;
}

export function drawNetwork(drawing: Drawing, marks: Marks): SVGElement {
  const width = drawing.width + 2 * kMargin;
  const height = drawing.height + 2 * kMargin;
  const outlines = drawing.groups
    .filter((group) => marks.selected(group.path))
    .map((group) => frame(group.x + 2, group.y + 2, group.w - 4, group.h - 4, "group"));
  const boxes = drawing.boxes.map((box) => {
    const classes = ["box"];
    if (marks.selected(box.path)) classes.push("selected");
    if (marks.wrong(box.path)) classes.push("error");
    return svg(
      "g",
      {
        class: classes.join(" "),
        "data-path": pathText(box.path),
        tabindex: 0,
        role: "button",
        "aria-label": describe(box),
        "aria-pressed": marks.selected(box.path) ? "true" : "false",
        onclick: (event: MouseEvent) => marks.pick(box.path, event.shiftKey),
        onkeydown: (event: KeyboardEvent) => {
          if (event.key !== "Enter" && event.key !== " ") return;
          event.preventDefault();
          marks.pick(box.path, event.shiftKey);
        },
      },
      frame(box.x + 3, box.y + 3, box.w - 6, box.h - 6, "hit"),
      ...symbol(box, marks),
    );
  });
  return svg(
    "svg",
    { width, height, viewBox: `${-kMargin} ${-kMargin} ${width} ${height}` },
    ...drawing.wires.map((wire) => line(wire.x1, wire.y1, wire.x2, wire.y2)),
    ...outlines,
    ...boxes,
  );
}
