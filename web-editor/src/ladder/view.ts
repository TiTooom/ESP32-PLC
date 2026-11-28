// The ladder editor on screen: the project on the left, the page chosen there in the
// middle, the errors below. A tool is chosen, then a place of a drawing, and the names are
// typed on the element. Every text goes in as text.
import type { ProjectError } from "../model/project_check.ts";
import { errorText, text } from "../ui/text.ts";
import type { Language, TextKey } from "../ui/text.ts";
import { h, update } from "./dom.ts";
import type { Child } from "./dom.ts";
import { drawNetwork, kMargin } from "./draw.ts";
import type { Marks, Offer } from "./draw.ts";
import { pathText } from "./edit.ts";
import type { Path } from "./edit.ts";
import { isOutputTool } from "./editor.ts";
import type { Editor, Tool } from "./editor.ts";
import { field, select } from "./fields.ts";
import type { Words } from "./fields.ts";
import { icon } from "./icons.ts";
import type { Icon } from "./icons.ts";
import { layout } from "./layout.ts";
import { popover } from "./popover.ts";
import { variables } from "./variables.ts";
import { zonesOf } from "./zones.ts";
import type { Zone } from "./zones.ts";

const kMinWidth = 640; // of a network drawing: the coils of short ones line up

// The tools, with their key; null parts those of elements from those of outputs.
const kTools: ([Tool, TextKey, string] | null)[] = [
  ["contact", "toolContact", "c"],
  ["contactOff", "toolContactOff", "x"],
  ["compare", "toolCompare", "k"],
  ["block", "toolBlock", "f"],
  null,
  ["coil", "toolCoil", "b"],
  ["coilOff", "toolCoilOff", "n"],
  ["set", "toolSet", "s"],
  ["reset", "toolReset", "r"],
];

type Page = "section" | "variables" | "board";

export interface EditorView {
  element: HTMLElement;
  draw(language: Language): void;
  // card: about the board, shown on its page. state: of the board, in a word.
  show(card: HTMLElement, state: string, alert: boolean): void;
  close(): void; // once the view is dropped
}

// True if `path` is `place` or lies in it, as the compiler writes them.
const within = (path: string, place: string) =>
  path === place || path.startsWith(`${place}.`) || path.startsWith(`${place}[`);

// warning: what to say about the keeping of the program, if anything.
export function createEditorView(editor: Editor, warning: () => TextKey | null): EditorView {
  // What is drawn here, and the card of the board, which others fill.
  const boardPlace = h("div", { class: "board-page", hidden: true });
  const element = h("div", { class: "editor" }, h("div"), boardPlace);
  let language: Language = "en";
  let board = { state: "", alert: false };
  let page: Page = "section";
  let tool: Tool | null = null;
  let blockType = editor.context.blocks[0]?.type ?? "";
  let rung: number | null = null; // whose buttons show
  let editing: string | null = null; // the place whose names are being typed
  let focusDue = false; // that of a form just opened
  let dragged: { network: number; path: Path } | null = null;

  const draw = () => {
    const say: Words = (key, values) => text(language, key, values);
    // A form belongs to the place it was opened on.
    if (editing !== null && editing !== place()) editing = null;
    boardPlace.hidden = page !== "board";
    update(element.firstElementChild!, whole(say));
    for (const placed of element.querySelectorAll<HTMLElement>("[data-x]")) {
      placed.style.left = `${placed.dataset.x}px`;
      placed.style.top = `${placed.dataset.y}px`;
      // The line makes room under its drawing for the whole form.
      const sheet = placed.parentElement!;
      const over = placed.offsetTop + placed.offsetHeight - sheet.offsetHeight;
      if (over > 0) sheet.style.marginBottom = `${over + 8}px`;
    }
    const first = element.querySelector<HTMLInputElement>(".popover input");
    if (focusDue && first !== null) {
      focusDue = false;
      first.focus();
      first.select();
    }
  };
  editor.listen(draw);

  // The selected place, as one text. None for several items.
  function place(): string | null {
    const { selection, program } = editor;
    return selection === null || selection.to !== undefined
      ? null
      : `${program}/${selection.network}/${pathText(selection.path)}`;
  }

  // What moves elements closes the form first: another one could take its place.
  function act(change: () => void): void {
    editing = null;
    change();
  }

  function open(): void {
    editing = place();
    focusDue = true;
    draw();
  }

  // Leaving a form by Escape keeps nothing of the field being typed.
  function shut(drop: boolean): void {
    const typed = document.activeElement;
    if (drop && typed instanceof HTMLInputElement && typed.closest(".popover") !== null) {
      typed.value = typed.getAttribute("data-value") ?? typed.value;
    }
    editing = null;
    draw();
  }

  function take(wanted: Tool | null): void {
    tool = tool === wanted ? null : wanted;
    editing = null;
    draw();
  }

  // Puts the tool in hand on a place, then puts it down.
  function put(network: number, zone: Zone, from?: Path): void {
    const used = tool;
    if (used === null) return;
    const before = editor.project;
    editing = null;
    const named = editor.place(used, network, zone, blockType, from);
    // A tool that did nothing stays in hand.
    if (named || editor.project !== before) tool = null;
    rung = null;
    if (named) open();
    else draw();
  }

  const iconButton = (
    name: Icon,
    label: string,
    action: string,
    press: () => void,
    enabled = true,
  ) =>
    h(
      "button",
      {
        type: "button",
        "data-action": action,
        title: label,
        "aria-label": label,
        disabled: !enabled,
        onclick: press,
      },
      icon(name),
    );

  function top(say: Words, errors: ProjectError[]): HTMLElement {
    const kept = warning();
    return h(
      "div",
      { class: "top" },
      iconButton(
        "undo",
        `${say("undo")} (Ctrl+Z)`,
        "undo",
        () => act(() => editor.undo()),
        editor.canUndo,
      ),
      iconButton(
        "redo",
        `${say("redo")} (Ctrl+Y)`,
        "redo",
        () => act(() => editor.redo()),
        editor.canRedo,
      ),
      h(
        "span",
        { class: errors.length === 0 ? "count" : "count warning" },
        say(errors.length === 0 ? "noError" : "errorTitle", { count: errors.length }),
      ),
      h(
        "span",
        { class: "refused warning", role: "alert" },
        editor.refused === null ? "" : errorText(language, editor.refused),
      ),
      h("span", { class: "draft warning" }, kept === null ? "" : say(kept)),
      h("span", { class: "local" }, say("draftOnly")),
      h("span", { class: board.alert ? "state warning" : "state", role: "status" }, board.state),
    );
  }

  function tree(say: Words, errors: ProjectError[]): HTMLElement {
    const { project, program } = editor;
    const go = (wanted: Page) => {
      page = wanted;
      tool = null;
      editing = null;
      draw();
    };
    const section = (name: string, i: number) => {
      const shown = page === "section" && i === program;
      const faulty = errors.some((error) => error.program === name);
      return h(
        "li",
        { "data-section": i, class: faulty ? "faulty" : "" },
        ...(shown
          ? [
              field("program-name", name, say("sectionName"), (typed) =>
                editor.renameProgram(typed.trim()),
              ),
              project.programs.length > 1
                ? iconButton("close", say("removeSection"), "remove-program", () =>
                    editor.removeProgram(),
                  )
                : null,
            ]
          : [
              h(
                "button",
                {
                  type: "button",
                  onclick: () => {
                    rung = null;
                    editor.selectProgram(i);
                    go("section");
                  },
                },
                name,
              ),
            ]),
      );
    };
    const entry = (wanted: Page, label: string) =>
      h(
        "button",
        {
          type: "button",
          class: "entry",
          "data-page": wanted,
          "aria-current": page === wanted ? "page" : "false",
          onclick: () => go(wanted),
        },
        label,
      );
    return h(
      "nav",
      { class: "tree" },
      h(
        "div",
        { class: "head" },
        h("span", {}, say("sections")),
        iconButton("add", say("addSection"), "add-program", () => {
          page = "section";
          rung = null;
          editor.addProgram();
        }),
      ),
      h("ul", {}, ...project.programs.map((found, i) => section(found.name, i))),
      entry("variables", `${say("variables")} (${project.variables.length})`),
      entry("board", say("boardPage")),
    );
  }

  function palette(say: Words): HTMLElement {
    const tools: Child[] = kTools.map((entry) => {
      if (entry === null) return h("span", { class: "gap" });
      const [name, key, letter] = entry;
      const label = `${say(key)} (${letter.toUpperCase()})`;
      return h(
        "button",
        {
          type: "button",
          "data-tool": name,
          title: label,
          "aria-label": label,
          "aria-pressed": tool === name ? "true" : "false",
          onclick: () => take(name),
        },
        icon(name),
      );
    });
    // The type of block goes with its tool.
    tools.splice(
      4,
      0,
      select(
        "blockType",
        blockType,
        say("blockType"),
        editor.context.blocks.map((block) => [block.type, block.type]),
        (chosen) => (blockType = chosen),
      ),
    );
    return h(
      "div",
      { class: "palette", role: "toolbar" },
      ...tools,
      h("span", { class: "gap" }),
      iconButton(
        "delete",
        `${say("delete")} (Del)`,
        "remove",
        () => act(() => editor.remove()),
        editor.selection !== null,
      ),
      h("span", { class: "hint" }, tool === null ? say("hintEdit") : say("hintPlace")),
    );
  }

  function marks(network: number, errors: ProjectError[], boxes: string[]): Marks {
    const { selection, project } = editor;
    const mine = selection?.network === network ? selection : null;
    // Each error is shown on the innermost box that holds it.
    const wrong = new Set(
      errors
        .filter((e) => e.program === project.programs[editor.program]!.name)
        .filter((e) => e.network === network)
        .map((e) => innermost(boxes, e.at)),
    );
    const pick = (path: Path, range: boolean) => {
      rung = null;
      editor.select(network, path, range);
    };
    return {
      selected(path: Path) {
        if (mine === null) return false;
        const first = mine.path[mine.path.length - 1];
        if (mine.to === undefined || typeof first !== "number") {
          return within(pathText(path), pathText(mine.path));
        }
        const held = mine.path.slice(0, -1);
        for (let i = first; i <= mine.to; i++) {
          if (within(pathText(path), pathText([...held, i]))) return true;
        }
        return false;
      },
      wrong: (path) => wrong.has(pathText(path)),
      address: (operand) =>
        project.variables.find((v) => v.name.toLowerCase() === operand.toLowerCase())?.address ??
        "",
      pick,
      open(path) {
        pick(path, false);
        open();
      },
    };
  }

  function section(say: Words, errors: ProjectError[]): Child[] {
    const list = editor.project.programs[editor.program]!.networks;
    const rungs = list.map((network, i) => {
      const drawing = layout(network, kMinWidth);
      const boxes = drawing.boxes.map((box) => pathText(box.path));
      const used = tool;
      const offer: Offer | null =
        used === null
          ? null
          : {
              zones: zonesOf(drawing, isOutputTool(used)),
              label: (zone) => `${say(toolText(used))}: ${pathText(zone.path)} ${zone.place}`,
              press: (zone) => put(i, zone),
              start: (zone) => (dragged = { network: i, path: zone.path }),
              end(zone) {
                const from = dragged;
                dragged = null;
                // Released elsewhere: a branch around what lies between.
                if (from?.network !== i || zone.place !== "parallel") return;
                if (pathText(from.path) !== pathText(zone.path)) put(i, zone, from.path);
              },
            };
      const picked = rung === i;
      const spot = editor.selection;
      const box =
        editing !== null && spot?.network === i
          ? drawing.boxes.find((b) => pathText(b.path) === pathText(spot.path))
          : undefined;
      return h(
        "article",
        { class: picked ? "rung picked" : "rung", "data-network": i },
        h(
          "div",
          { class: "rail" },
          h(
            "button",
            {
              type: "button",
              "data-action": "rung",
              "aria-label": say("network", { number: i + 1 }),
              "aria-pressed": picked ? "true" : "false",
              onclick: () => {
                rung = picked ? null : i;
                editor.deselect();
              },
            },
            String(i + 1),
          ),
          ...(picked
            ? [
                iconButton(
                  "up",
                  say("moveUp"),
                  "network-up",
                  () => {
                    rung = i - 1;
                    editor.moveNetwork(i, -1);
                  },
                  i > 0,
                ),
                iconButton(
                  "down",
                  say("moveDown"),
                  "network-down",
                  () => {
                    rung = i + 1;
                    editor.moveNetwork(i, 1);
                  },
                  i < list.length - 1,
                ),
                iconButton("delete", say("removeNetwork"), "network-remove", () => {
                  rung = null;
                  editor.removeNetwork(i);
                }),
              ]
            : []),
        ),
        h(
          "div",
          { class: "body" },
          field(
            "comment",
            network.comment ?? "",
            say("comment"),
            (comment) => editor.commentNetwork(i, comment),
            { placeholder: say("comment"), class: "comment" },
          ),
          h(
            "div",
            { class: "sheet" },
            drawNetwork(drawing, marks(i, errors, boxes), offer),
            box === undefined
              ? null
              : popover(
                  say,
                  editor,
                  { x: box.x + kMargin, y: box.y + box.h + kMargin, key: editing! },
                  () => shut(false),
                ),
          ),
        ),
      );
    });
    return [
      palette(say),
      h("div", { class: "rungs" }, ...rungs),
      h(
        "button",
        {
          type: "button",
          class: "more",
          "data-action": "add-network",
          onclick: () => {
            // At the end of the section.
            rung = null;
            editor.deselect();
            editor.addNetwork();
          },
        },
        icon("add"),
        say("addNetwork"),
      ),
    ];
  }

  // What may be typed as an operand.
  function names(): HTMLElement {
    const { project, context } = editor;
    const offered = project.variables.map((v) => v.name);
    for (let i = 0; i < context.board.inputs; i++) offered.push(`%I${i}`);
    for (let i = 0; i < context.board.outputs; i++) offered.push(`%Q${i}`);
    return h(
      "datalist",
      { id: "plc-names" },
      ...offered.map((name) => h("option", { value: name })),
    );
  }

  // Shows the place of an error.
  function show(error: ProjectError): void {
    const program = editor.project.programs.findIndex((p) => p.name === error.program);
    if (program < 0 || error.network === undefined) {
      // An error of no network is one of the variables.
      page = "variables";
      draw();
      return;
    }
    page = "section";
    rung = null;
    editor.selectProgram(program);
    const network = editor.project.programs[program]!.networks[error.network]!;
    const drawing = layout(network, kMinWidth);
    const boxes = drawing.boxes.map((box) => pathText(box.path));
    const found = innermost(boxes, error.at);
    const box = drawing.boxes.find((b) => pathText(b.path) === found);
    if (box !== undefined) editor.select(error.network, box.path);
    else draw();
  }

  function errorList(say: Words, errors: ProjectError[]): HTMLElement {
    const where = (error: ProjectError) =>
      error.program === undefined
        ? say("variables")
        : `${error.program}, ${say("network", { number: (error.network ?? 0) + 1 })}`;
    return h(
      "section",
      { class: "errors", hidden: errors.length === 0 },
      h(
        "ul",
        {},
        ...errors.map((error) =>
          h(
            "li",
            {},
            h(
              "button",
              { type: "button", onclick: () => show(error) },
              `${where(error)} : ${errorText(language, error.code)}` +
                (error.detail === undefined ? "" : ` (${error.detail})`),
            ),
          ),
        ),
      ),
    );
  }

  function whole(say: Words): HTMLElement {
    const errors = editor.errors();
    const main: Child[] =
      page === "section"
        ? section(say, errors)
        : page === "variables"
          ? [variables(say, editor)]
          : [];
    return h(
      "div",
      {},
      top(say, errors),
      tree(say, errors),
      h("main", { class: "work", "data-key": page, hidden: page === "board" }, ...main),
      errorList(say, errors),
      names(),
    );
  }

  // Heard on the whole page: the element that had the focus may be gone after a change.
  const keys = (event: KeyboardEvent) => {
    // A view that is not on screen hears nothing.
    if (!element.isConnected) return;
    if (event.key === "Escape") {
      if (editing !== null) shut(true);
      else if (tool !== null) take(null);
      else editor.deselect();
      event.preventDefault();
      return;
    }
    // In a field, the keys edit its text.
    if ((event.target as Element).matches("input, select, textarea")) return;
    const letter = event.key.toLowerCase();
    // On the page of the board, nothing of the program shows.
    if (page === "board") return;
    if (event.ctrlKey || event.metaKey) {
      if (letter === "z" && !event.shiftKey) act(() => editor.undo());
      else if (letter === "y" || letter === "z") act(() => editor.redo());
      else return;
    } else if (page !== "section" || event.altKey || event.repeat) {
      return;
    } else if (event.key === "Delete") {
      act(() => editor.remove());
    } else {
      const found = kTools.find((entry) => entry?.[2] === letter);
      if (!found) return;
      take(found[0]);
    }
    event.preventDefault();
  };
  // A drag released away from every place is given up.
  const release = () => queueMicrotask(() => (dragged = null));
  document.addEventListener("keydown", keys);
  document.addEventListener("pointerup", release);

  return {
    element,
    draw(wanted) {
      language = wanted;
      draw();
    },
    show(card, state, alert) {
      if (boardPlace.firstChild !== card) boardPlace.replaceChildren(card);
      if (board.state === state && board.alert === alert) return;
      board = { state, alert };
      draw();
    },
    close() {
      document.removeEventListener("keydown", keys);
      document.removeEventListener("pointerup", release);
    },
  };
}

const toolText = (tool: Tool): TextKey => kTools.find((entry) => entry?.[0] === tool)![1];

// The box that holds a place of a network, as the compiler writes it; the innermost one.
function innermost(boxes: string[], at: string): string {
  return boxes
    .filter((box) => within(at, box))
    .reduce((best, box) => (box.length > best.length ? box : best), "");
}
