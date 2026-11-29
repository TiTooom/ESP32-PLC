// A chart as a drawing: its links, and one symbol for each part and action.
import { svg } from "../ladder/dom.ts";
import { pathText } from "../ladder/edit.ts";
import type { ChartPath } from "./edit.ts";
import { actionText, cut, kStep } from "./layout.ts";
import type { ChartBox, ChartDrawing, ChartZone } from "./layout.ts";

export interface ChartMarks {
  selected(path: ChartPath): boolean;
  wrong(path: ChartPath): boolean; // an error is on this box
  pick(path: ChartPath): void;
  open(path: ChartPath): void; // to type its names
}

// The places offered to the tool in hand.
export interface ChartOffer {
  zones: ChartZone[];
  label(zone: ChartZone): string;
  press(zone: ChartZone): void;
}

const line = (x1: number, y1: number, x2: number, y2: number, kind = "wire") =>
  svg("line", { x1, y1, x2, y2, class: kind });

const label = (x: number, y: number, text: string, kind = "name", anchor = "middle") =>
  svg("text", { x, y, class: kind, "text-anchor": anchor }, text);

const frame = (x: number, y: number, width: number, height: number, kind: string) =>
  svg("rect", { x, y, width, height, class: kind, rx: kind === "hit" ? 4 : 0 });

function symbol(box: ChartBox): SVGElement[] {
  const { x, y, w, h, axis, node } = box;
  switch (node.kind) {
    case "step":
      return [
        frame(x, y, kStep, kStep, "symbol"),
        // A second line inside marks the initial step.
        ...(node.initial === true
          ? [frame(x + 4, y + 4, kStep - 8, kStep - 8, "symbol")]
          : []),
        label(axis, y + kStep / 2 + 5, String(node.number), "mark"),
      ];
    case "transition": {
      const middle = y + h / 2;
      return [
        line(axis, y, axis, y + h),
        line(axis - 14, middle, axis + 14, middle, "symbol bar"),
        label(
          axis + 22,
          middle + 5,
          cut(node.condition === "" ? "?" : node.condition),
          "name",
          "start",
        ),
      ];
    }
    case "jump":
      return [
        line(axis, y, axis, y + 14, "symbol"),
        svg("path", {
          class: "symbol",
          d: `M ${axis - 6} ${y + 9} L ${axis} ${y + 17} L ${axis + 6} ${y + 9}`,
        }),
        label(axis, y + 32, `X${node.step}`, "mark"),
      ];
    case "choice":
    case "parallel":
      return [];
    default:
      return [
        frame(x, y, w, h, "symbol"),
        label(x + 6, y + h / 2 + 5, cut(actionText(node)), "name", "start"),
      ];
  }
}

function describe(node: ChartBox["node"]): string {
  switch (node.kind) {
    case "step":
      return `step ${node.number}`;
    case "transition":
      return `transition ${node.condition === "" ? "?" : node.condition}`;
    case "jump":
      return `jump ${node.step}`;
    case "choice":
    case "parallel":
      return node.kind;
    default:
      return `action ${actionText(node)}`;
  }
}

// A key that stands for a click.
const pressed = (event: KeyboardEvent) => event.key === "Enter" || event.key === " ";

function offered(offer: ChartOffer, zone: ChartZone): SVGElement {
  const { x, y } = zone.at;
  return svg(
    "g",
    {
      class: `zone zone-${zone.place}`,
      "data-zone": `${pathText(zone.path)}|${zone.place}`,
      tabindex: 0,
      role: "button",
      "aria-label": offer.label(zone),
      onclick: () => offer.press(zone),
      onkeydown: (event: KeyboardEvent) => {
        if (!pressed(event)) return;
        event.preventDefault();
        offer.press(zone);
      },
    },
    svg("rect", { x: x - 11, y: y - 11, width: 22, height: 22, rx: 4 }),
    svg("circle", { cx: x, cy: y, r: 4.5 }),
  );
}

export function drawChart(
  drawing: ChartDrawing,
  marks: ChartMarks,
  offer: ChartOffer | null,
  scale: number, // of what is shown, to what is laid out
): SVGElement {
  const { width, height } = drawing;
  const rails = drawing.rails.flatMap(({ x1, x2, y, double }) =>
    double
      ? [line(x1 - 8, y - 2, x2 + 8, y - 2), line(x1 - 8, y + 2, x2 + 8, y + 2)]
      : [line(x1, y, x2, y)],
  );
  const boxes = drawing.boxes.map((box) => {
    const classes = ["box", `part-${box.node.kind}`];
    if (marks.selected(box.path)) classes.push("selected");
    if (marks.wrong(box.path)) classes.push("error");
    return svg(
      "g",
      {
        class: classes.join(" "),
        "data-path": pathText(box.path),
        tabindex: 0,
        role: "button",
        "aria-label": describe(box.node),
        "aria-pressed": marks.selected(box.path) ? "true" : "false",
        onclick: () => marks.pick(box.path),
        ondblclick: () => marks.open(box.path),
        onkeydown: (event: KeyboardEvent) => {
          if (!pressed(event)) return;
          event.preventDefault();
          if (event.key === "Enter") marks.open(box.path);
          else marks.pick(box.path);
        },
      },
      frame(box.x - 2, box.y, box.w + 4, box.h, "hit"),
      ...symbol(box),
    );
  });
  return svg(
    "svg",
    {
      width: width * scale,
      height: height * scale,
      viewBox: `0 0 ${width} ${height}`,
    },
    // In groups of their own: a change of the outlines leaves each box where it is.
    svg("g", {}, ...drawing.wires.map((w) => line(w.x1, w.y1, w.x2, w.y2)), ...rails),
    svg("g", {}, ...boxes),
    svg("g", {}, ...(offer === null ? [] : offer.zones.map((zone) => offered(offer, zone)))),
  );
}
