// The page of a code box: its name and kind, its pins in a table, its code, what is wrong
// in it, and the bench that tries it. Every text goes in as text.
import { kMaxCode } from "../compiler/box_language.ts";
import { h } from "../ladder/dom.ts";
import type { Child } from "../ladder/dom.ts";
import { parseOperand } from "../ladder/edit.ts";
import type { Editor } from "../ladder/editor.ts";
import { check, field, select } from "../ladder/fields.ts";
import type { Words } from "../ladder/fields.ts";
import { icon } from "../ladder/icons.ts";
import { formatValue } from "../ladder/watch.ts";
import { durationOf } from "../model/condition.ts";
import { kLoopLimit } from "../model/project.ts";
import type { BoxKind, BoxPin, CodeBox, VariableType } from "../model/project.ts";
import type { ProjectError } from "../model/project_check.ts";
import { helpButton } from "../ui/help.ts";
import { errorText } from "../ui/text.ts";
import type { Language, TextKey } from "../ui/text.ts";
import { kFaultTexts } from "../sim/panel.ts";
import type { Bench } from "./bench.ts";
import { closing, enter, format, pieces, shift } from "./code_text.ts";
import type { Edit } from "./code_text.ts";

const kTypes: VariableType[] = ["BOOL", "INT", "DINT", "REAL", "TIME"];
const kKinds: [BoxKind, TextKey][] = [
  ["function", "kindFunction"],
  ["block", "kindBlock"],
  ["action", "kindAction"],
];
const kDirections: Record<BoxPin["direction"], TextKey> = {
  in: "pinIn",
  out: "pinOut",
  memory: "dirMemory",
};

export interface BoxScreen {
  language: Language;
  index: number; // of the box shown
  bench: Bench;
  removed(): void; // once the box shown is gone
  run(): void; // or pause the bench
  step(): void;
  restart(): void;
  activate(on: boolean): void;
  set(pin: string, value: number | boolean): void;
}

const button = (
  action: string,
  content: Child[],
  press: () => void,
  more: Record<string, string | boolean> = {},
) => h("button", { type: "button", "data-action": action, onclick: press, ...more }, ...content);

function heading(say: Words, editor: Editor, box: CodeBox, screen: BoxScreen): HTMLElement {
  const { index } = screen;
  return h(
    "div",
    { class: "box-head" },
    field("box-name", box.name, say("boxName"), (typed) =>
      editor.changeBox(index, { name: typed.trim() }),
    ),
    select(
      "box-kind",
      box.kind,
      say("boxKind"),
      kKinds.map(([kind, key]) => [kind, say(key)]),
      (kind) => editor.changeBox(index, { kind: kind as BoxKind }),
    ),
    helpButton("boxes"),
    button(
      "remove-box",
      [icon("delete"), say("removeBox")],
      () => {
        editor.removeBox(index);
        screen.removed();
      },
    ),
  );
}

function pins(say: Words, editor: Editor, box: CodeBox, index: number): HTMLElement {
  const directions = Object.keys(kDirections).filter(
    (direction) => direction !== "memory" || box.kind !== "function",
  ) as BoxPin["direction"][];
  const row = (pin: BoxPin, i: number) => {
    const change = (patch: Partial<BoxPin>) => editor.changePin(index, i, patch);
    const cells = [
      field("p-name", pin.name, say("name"), (typed) => change({ name: typed.trim() })),
      select(
        "p-type",
        pin.type,
        say("type"),
        kTypes.map((type) => [type, type]),
        (type) => change({ type: type as VariableType }),
      ),
      select(
        "p-direction",
        pin.direction,
        say("direction"),
        directions.map((direction) => [direction, say(kDirections[direction])]),
        (direction) => change({ direction: direction as BoxPin["direction"] }),
      ),
      field(
        "p-initial",
        pin.initial === undefined ? "" : String(pin.initial),
        say("initial"),
        (typed) => {
          let value = parseOperand(typed);
          if (pin.type === "BOOL" && (value === 0 || value === 1)) value = value === 1;
          change({ initial: value as BoxPin["initial"] });
        },
        { disabled: pin.direction !== "memory" },
      ),
      button("remove-pin", [icon("close")], () => editor.removePin(index, i), {
        title: say("delete"),
        "aria-label": say("delete"),
      }),
    ];
    return h("tr", { "data-pin": i }, ...cells.map((cell) => h("td", {}, cell)));
  };
  const heads: TextKey[] = ["name", "type", "direction", "initial"];
  return h(
    "div",
    {},
    h("h3", {}, say("pins")),
    h(
      "table",
      {},
      h("thead", {}, h("tr", {}, ...heads.map((key) => h("th", {}, say(key))), h("th"))),
      h("tbody", {}, ...box.pins.map(row)),
    ),
    button("add-pin", [icon("add"), say("addPin")], () => editor.addPin(index)),
  );
}

// Changes the code as if typed, so that the browser can undo it.
function put(area: HTMLTextAreaElement, edit: Edit): void {
  const { from, to, text, start, end } = edit;
  // The limit of the field does not hold back what is put by a program.
  if (area.value.length - (to - from) + text.length > kMaxCode) return;
  area.setSelectionRange(from, to);
  const command = text === "" ? "delete" : "insertText";
  const done =
    area.value.slice(from, to) === text || document.execCommand(command, false, text);
  // Without the command the text is changed all the same, with no way back.
  if (!done) {
    area.setRangeText(text, from, to);
    area.dispatchEvent(new Event("input"));
  }
  area.setSelectionRange(start, end);
}

// In the code, the keys indent it: a Tab moves the text and not the focus, which Escape
// takes away.
function indented(event: KeyboardEvent): void {
  if (event.ctrlKey || event.metaKey || event.altKey || event.isComposing) return;
  const area = event.target as HTMLTextAreaElement;
  const { value, selectionStart: from, selectionEnd: to } = area;
  if (event.key === "Escape") return area.blur();
  const edit =
    event.key === "Tab"
      ? shift(value, from, to, event.shiftKey)
      : event.key === "Enter"
        ? enter(value, from, to)
        : event.key === "}"
          ? closing(value, from, to)
          : null;
  if (edit === null) return;
  event.preventDefault();
  put(area, edit);
}

// Draws the numbers of the lines of the code shown, and its colours under what is typed.
export function paintCode(root: Element): void {
  const area = root.querySelector<HTMLTextAreaElement>("textarea.code");
  if (area === null) return;
  const held = area.closest(".code-area")!;
  const parts = pieces(area.value).map(([colour, text]) =>
    colour === "" ? text : h("span", { class: colour }, text),
  );
  // A line more than the text, so that its last one has its height.
  held.querySelector(".highlight")!.replaceChildren(...parts, "\n ");
  const gutter = held.querySelector<HTMLElement>(".gutter")!;
  const wrong = gutter.dataset.wrong!.split(" ");
  gutter.replaceChildren(
    ...area.value.split("\n").map((_, i) => {
      const line = String(i + 1);
      return h("span", wrong.includes(line) ? { class: "wrong" } : {}, line);
    }),
  );
}

// Puts the cursor at a line and a column of the code, and shows it.
export function leadTo(area: HTMLTextAreaElement, line: number, column: number): void {
  const at = offsetOf(area.value, line, column);
  area.focus();
  area.setSelectionRange(at, at);
  const numbers = area.closest(".code-area")!.querySelectorAll(".gutter span");
  numbers[line - 1]?.scrollIntoView({ block: "nearest" });
}

// The place of a line and a column, from 1, in a text.
export function offsetOf(code: string, line: number, column: number): number {
  const lines = code.split("\n");
  const before = lines.slice(0, line - 1).reduce((total, held) => total + held.length + 1, 0);
  return Math.min(before + column - 1, code.length);
}

function code(say: Words, editor: Editor, box: CodeBox, screen: BoxScreen): HTMLElement {
  const errors = editor
    .errors()
    .filter((error) => error.box === box.name && error.line !== undefined);
  const said = (error: ProjectError) =>
    `${say("atLine", { line: error.line!, column: error.column! })} : ` +
    errorText(screen.language, error.code) +
    (error.detail ? ` (${error.detail})` : "");
  return h(
    "div",
    {},
    h(
      "div",
      { class: "code-head" },
      h("h3", {}, say("code"), " ", helpButton("code")),
      button(
        "indent-code",
        [say("indentCode")],
        () => {
          const typed = editor.project.boxes![screen.index]!.code;
          const done = format(typed);
          if (done !== typed && done.length <= kMaxCode) {
            editor.changeBox(screen.index, { code: done });
          }
        },
        { class: "command" },
      ),
      h(
        "label",
        { class: "loops" },
        say("loopLimit"),
        field("box-loops", String(box.loopLimit ?? kLoopLimit), say("loopLimit"), (typed) => {
          const read = parseOperand(typed) ?? kLoopLimit; // empty: the usual one
          const limit = typeof read === "number" ? read : Number.NaN;
          editor.changeBox(screen.index, { loopLimit: limit });
        }),
      ),
    ),
    h(
      "div",
      { class: "code-area" },
      // Filled once on screen, from what the field then holds.
      h("div", {
        class: "gutter",
        "aria-hidden": "true",
        "data-wrong": errors.map((error) => error.line).join(" "),
      }),
      h(
        "div",
        { class: "layers" },
        h("pre", { class: "highlight", "aria-hidden": "true" }),
        h("textarea", {
          class: "code",
          "data-field": "code",
          "aria-label": say("code"),
          spellcheck: "false",
          autocomplete: "off",
          autocapitalize: "off",
          wrap: "off",
          maxlength: String(kMaxCode),
          value: box.code,
          onkeydown: indented,
          oninput: (event: Event) =>
            paintCode((event.target as Element).closest(".box-page")!),
          // Kept as the field is left: a key may change the text without telling.
          onblur: (event: Event) => {
            const typed = (event.target as HTMLTextAreaElement).value;
            // A field that goes away with its box has nothing to keep.
            if (editor.project.boxes?.[screen.index] !== box || typed === box.code) return;
            editor.changeBox(screen.index, { code: typed });
          },
        }),
      ),
    ),
    h(
      "ul",
      { class: "code-errors" },
      ...errors.map((error) =>
        h(
          "li",
          {},
          h(
            "button",
            {
              type: "button",
              onclick: () => {
                const area = document.querySelector<HTMLTextAreaElement>("textarea.code")!;
                leadTo(area, error.line!, error.column!);
              },
            },
            said(error),
          ),
        ),
      ),
    ),
  );
}

const seconds = (ms: number) => (ms / 1000).toFixed(2);

const shownValue = (bench: Bench, pin: string) => {
  const value = bench.value(pin);
  return value === undefined ? "" : formatValue(value);
};

function bench(say: Words, box: CodeBox, screen: BoxScreen): HTMLElement {
  const { bench: tried } = screen;
  const { simulation } = tried;
  const going = simulation.ready && simulation.fault === null;
  const row = (pin: BoxPin) => {
    const given = tried.given(pin.name);
    const value =
      pin.direction !== "in"
        ? h("output", { "data-bench-value": pin.name }, shownValue(tried, pin.name))
        : pin.type === "BOOL"
          ? check(`bench-${pin.name}`, given === true, pin.name, (on) =>
              screen.set(pin.name, on),
            )
          : field(`bench-${pin.name}`, String(given), pin.name, (typed) => {
              let read = parseOperand(typed);
              // A time may be typed as in the code.
              if (pin.type === "TIME" && typeof read === "string") {
                read = durationOf(read) ?? read;
              }
              if (typeof read === "number") screen.set(pin.name, read);
            });
    return h(
      "tr",
      { "data-key": pin.name },
      h("td", {}, pin.name),
      h("td", {}, pin.type),
      h("td", {}, say(kDirections[pin.direction])),
      h("td", {}, value),
    );
  };
  return h(
    "div",
    { class: "bench" },
    h("h3", {}, say("bench"), " ", helpButton("bench")),
    h(
      "div",
      { class: "line" },
      box.kind === "action"
        ? h(
            "label",
            { class: "line" },
            check("bench-active", tried.active, say("benchActive"), (on) =>
              screen.activate(on),
            ),
            say("benchActive"),
          )
        : null,
      button(
        "bench-run",
        [say(simulation.running ? "simPause" : "simRun")],
        () => screen.run(),
        { class: "command", disabled: !going },
      ),
      button("bench-step", [say("simStep")], () => screen.step(), {
        class: "command",
        disabled: !going,
      }),
      button("bench-restart", [say("simRestart")], () => screen.restart(), {
        class: "command",
      }),
      h("span", { class: "time" }, say("simTime", { seconds: seconds(simulation.time) })),
      h(
        "span",
        { class: "warning", role: "status" },
        !simulation.ready
          ? say("fixErrors")
          : simulation.fault === null
            ? ""
            : say("simFault", {
                code: say(
                  kFaultTexts[simulation.fault],
                ),
              }),
      ),
    ),
    h("table", {}, h("tbody", {}, ...box.pins.map(row))),
  );
}

// Brings what changes at each scan of the bench up to date.
export function paintBench(say: Words, root: Element, tried: Bench): void {
  const time = root.querySelector(".bench .time");
  if (time !== null) {
    time.textContent = say("simTime", { seconds: seconds(tried.simulation.time) });
  }
  for (const value of root.querySelectorAll<HTMLElement>("[data-bench-value]")) {
    value.textContent = shownValue(tried, value.dataset.benchValue!);
  }
}

export function boxPage(say: Words, editor: Editor, screen: BoxScreen): HTMLElement {
  const box = editor.project.boxes![screen.index]!;
  // The bench follows the box shown.
  screen.bench.load(box);
  return h(
    "div",
    { class: "box-page", "data-key": `box-${screen.index}` },
    heading(say, editor, box, screen),
    pins(say, editor, box, screen.index),
    code(say, editor, box, screen),
    bench(say, box, screen),
  );
}
