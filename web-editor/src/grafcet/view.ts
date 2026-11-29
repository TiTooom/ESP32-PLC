// A GRAFCET program on screen: its tools, its drawing and the form of what is selected.
import type { Part } from "../model/project.ts";
import type { ProjectError } from "../model/project_check.ts";
import { helpButton } from "../ui/help.ts";
import type { TextKey } from "../ui/text.ts";
import { h } from "../ladder/dom.ts";
import type { Child } from "../ladder/dom.ts";
import { innermost, pathText } from "../ladder/edit.ts";
import type { Editor } from "../ladder/editor.ts";
import type { Words } from "../ladder/fields.ts";
import { icon } from "../ladder/icons.ts";
import { drawChart } from "./draw.ts";
import { kChartTools, nodeIn, targetsOf } from "./edit.ts";
import type { ChartPath, ChartTool } from "./edit.ts";
import { layout, zonesOf } from "./layout.ts";
import type { ChartZone } from "./layout.ts";
import { chartPopover } from "./popover.ts";

// The tools of a chart, with their key.
export const kChartKeys: Record<ChartTool, [name: TextKey, key: string]> = {
  step: ["toolStep", "e"],
  choice: ["toolChoice", "o"],
  parallel: ["toolParallel", "p"],
  jump: ["toolJump", "j"],
  action: ["toolAction", "a"],
};

export const isChartTool = (tool: string): tool is ChartTool =>
  Object.hasOwn(kChartKeys, tool);

const kAround = 28; // of a drawing in its page
const kLargest = 1.5; // a chart is not drawn larger than this
const kForm = 264; // the width of a form

// What the view of the editor holds for a chart, and what it is asked.
export interface ChartScreen {
  tool: ChartTool | null;
  editing: string | null; // the key of the form open, if any
  room: number; // the width of the page, 0 while it is not known
  take(tool: ChartTool): void;
  put(zone: ChartZone): void;
  pick(path: ChartPath): void;
  open(): void; // the form of what is selected
  close(): void;
  remove(): void;
}

function palette(say: Words, editor: Editor, screen: ChartScreen): HTMLElement {
  const tools: Child[] = kChartTools.map((name) => {
    const [key, letter] = kChartKeys[name];
    const label = `${say(key)} (${letter.toUpperCase()})`;
    return h(
      "button",
      {
        type: "button",
        "data-tool": name,
        title: label,
        "aria-label": label,
        "aria-pressed": screen.tool === name ? "true" : "false",
        onclick: () => screen.take(name),
      },
      icon(name),
    );
  });
  const remove = `${say("delete")} (Del)`;
  return h(
    "div",
    { class: "palette", role: "toolbar", "data-key": "chart" },
    ...tools,
    h("span", { class: "gap" }),
    h(
      "button",
      {
        type: "button",
        "data-action": "remove",
        title: remove,
        "aria-label": remove,
        disabled: editor.part === null,
        onclick: () => screen.remove(),
      },
      icon("delete"),
    ),
    h(
      "span",
      { class: "hint" },
      say(screen.tool === null ? "hintChart" : "hintChartPlace"),
    ),
    helpButton("grafcet"),
  );
}

export function chartSection(
  say: Words,
  editor: Editor,
  errors: ProjectError[],
  screen: ChartScreen,
): HTMLElement[] {
  const chart = editor.chart();
  const drawing = layout(chart);
  const boxes = drawing.boxes.map((box) => pathText(box.path));
  const name = editor.project.programs[editor.program]!.name;
  // Each error is shown on the innermost box that holds it.
  const wrong = new Set(
    errors.filter((e) => e.program === name).map((e) => innermost(boxes, e.at)),
  );
  const selected = editor.part === null ? null : pathText(editor.part);
  const { tool } = screen;
  const offer =
    tool === null
      ? null
      : {
          zones: zonesOf(drawing, tool, targetsOf(chart, tool)),
          label: (zone: ChartZone) =>
            `${say(kChartKeys[tool][0])}: ${pathText(zone.path)} ${zone.place}`,
          press: (zone: ChartZone) => screen.put(zone),
        };
  const box =
    screen.editing === null
      ? undefined
      : drawing.boxes.find((found) => pathText(found.path) === selected);
  // A chart narrower than the page is drawn larger.
  const fitting = (screen.room - kAround) / drawing.width;
  const scale = Math.min(Math.max(fitting, 1), kLargest);
  // A form by the right end goes no further than the page, or than a wider drawing.
  const shown = drawing.width * scale;
  const furthest = Math.max(shown, (screen.room - kAround + shown) / 2) - kForm;
  const marks = {
    selected: (path: ChartPath) => pathText(path) === selected,
    wrong: (path: ChartPath) => wrong.has(pathText(path)),
    pick: (path: ChartPath) => screen.pick(path),
    open(path: ChartPath) {
      screen.pick(path);
      screen.open();
    },
  };
  return [
    palette(say, editor, screen),
    h(
      "div",
      { class: "chart", "data-key": "chart" },
      h(
        "div",
        { class: "sheet" },
        drawChart(drawing, marks, offer, scale),
        box === undefined
          ? null
          : chartPopover(
              say,
              editor,
              {
                x: Math.max(0, Math.min(box.x * scale, furthest)),
                y: (box.y + box.h) * scale + 4,
                key: screen.editing!,
              },
              () => screen.close(),
            ),
      ),
    ),
  ];
}

// The number of the step that a place of a chart follows, or null.
function stepBefore(chart: Part[], path: ChartPath): number | null {
  for (let length = path.length; length > 1; length--) {
    for (let index = path[length - 1]; typeof index === "number" && index >= 0; index--) {
      const part = nodeIn(chart, [...path.slice(0, length - 1), index]);
      if (part?.kind === "step") return part.number;
    }
  }
  return null;
}

// Where an error of a chart is, in words.
export function chartPlace(say: Words, chart: Part[], at: string): string {
  const path: ChartPath = (at.match(/[A-Za-z_]+|[0-9]+/g) ?? []).map((piece) =>
    /^[0-9]/.test(piece) ? Number(piece) : piece,
  );
  // The innermost part or action that the path goes through.
  for (let length = path.length; length > 1; length--) {
    const held = path.slice(0, length);
    const node = nodeIn(chart, held);
    if (node === undefined) continue;
    if (node.kind === "step") return say("atStep", { number: node.number });
    if (held.at(-2) === "actions") {
      const step = nodeIn(chart, held.slice(0, -2));
      if (step?.kind === "step") return say("atAction", { number: step.number });
    }
    const number = stepBefore(chart, held);
    return number === null ? say("atChart") : say("atTransition", { number });
  }
  return say("atChart");
}
