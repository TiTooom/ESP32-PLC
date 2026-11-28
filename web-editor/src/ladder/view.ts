// The ladder editor on screen. It draws what the editor holds, and tells it what the user
// does. Every text goes in as text.
import type { PinInfo } from "../compiler/catalog.ts";
import { isName } from "../model/project.ts";
import type { Block, Operand, Variable, VariableType } from "../model/project.ts";
import type { ProjectError } from "../model/project_check.ts";
import { errorText, text } from "../ui/text.ts";
import type { Language, TextKey } from "../ui/text.ts";
import { h, update } from "./dom.ts";
import type { Child } from "./dom.ts";
import { drawNetwork } from "./draw.ts";
import type { Marks } from "./draw.ts";
import { enclosing, parseOperand, pathText } from "./edit.ts";
import type { Node, Path, Side } from "./edit.ts";
import type { Editor, NewElement } from "./editor.ts";
import { layout } from "./layout.ts";

const kMinWidth = 640; // of a network drawing: the coils of short ones line up
const kTypes: VariableType[] = ["BOOL", "INT", "DINT", "REAL", "TIME"];
const kSides: [Side, TextKey][] = [
  ["before", "sideBefore"],
  ["after", "sideAfter"],
  ["parallel", "sideParallel"],
];

export interface EditorView {
  element: HTMLElement;
  draw(language: Language): void;
  close(): void; // once the view is dropped
}

type Words = (key: TextKey, values?: Record<string, string | number>) => string;

// True if `path` is `place` or lies in it, as the compiler writes them.
const within = (path: string, place: string) =>
  path === place || path.startsWith(`${place}.`) || path.startsWith(`${place}[`);

// warning: what to say about the keeping of the program, if anything.
export function createEditorView(editor: Editor, warning: () => TextKey | null): EditorView {
  const element = h("div", { class: "editor" }, h("div"));
  let language: Language = "en";
  let side: Side = "after";
  let blockType = editor.context.blocks[0]?.type ?? "";

  const draw = () => {
    const say: Words = (key, values) => text(language, key, values);
    update(element.firstElementChild!, whole(say));
  };
  editor.listen(draw);

  const button = (
    say: Words,
    key: TextKey,
    action: string,
    press: () => void,
    enabled = true,
  ) =>
    h(
      "button",
      { type: "button", "data-action": action, disabled: !enabled, onclick: press },
      say(key),
    );

  // A text field that tells its new content once left.
  const input = (
    field: string,
    value: string,
    label: string,
    told: (typed: string) => void,
    more: Record<string, string | boolean> = {},
  ) =>
    h("input", {
      type: "text",
      "data-field": field,
      "aria-label": label,
      autocomplete: "off",
      spellcheck: "false",
      ...more,
      value,
      onchange: (event: Event) => {
        const field = event.target as HTMLInputElement;
        told(field.value);
        // Refused or put in form, what was typed gives way to what is kept.
        field.value = field.getAttribute("data-value") ?? "";
      },
    });

  const select = (
    field: string,
    value: string,
    label: string,
    options: [string, string][],
    chosen: (value: string) => void,
    disabled = false,
  ) =>
    h(
      "select",
      {
        "data-field": field,
        "aria-label": label,
        disabled,
        value,
        onchange: (event: Event) => chosen((event.target as HTMLSelectElement).value),
      },
      ...options.map(([option, shown]) =>
        h("option", { value: option, selected: option === value }, shown),
      ),
    );

  const check = (field: string, checked: boolean, told: (checked: boolean) => void) =>
    h("input", {
      type: "checkbox",
      "data-field": field,
      checked,
      onchange: (event: Event) => told((event.target as HTMLInputElement).checked),
    });

  function programs(say: Words): HTMLElement {
    const { project, program } = editor;
    return h(
      "div",
      { class: "bar" },
      h("span", {}, say("programLabel")),
      select(
        "program",
        String(program),
        say("programLabel"),
        project.programs.map((found, i) => [String(i), found.name]),
        (chosen) => editor.selectProgram(Number(chosen)),
      ),
      input("program-name", project.programs[program]!.name, say("programName"), (name) =>
        editor.renameProgram(name.trim()),
      ),
      button(say, "addProgram", "add-program", () => editor.addProgram()),
      button(
        say,
        "removeProgram",
        "remove-program",
        () => editor.removeProgram(),
        project.programs.length > 1,
      ),
    );
  }

  function toolbar(say: Words): HTMLElement {
    const selection = editor.selection;
    const network =
      selection === null
        ? undefined
        : editor.project.programs[editor.program]!.networks[selection.network];
    const picked = network !== undefined;
    // Beside no condition at all, an element would decide nothing.
    const node = editor.node();
    const bare = node !== undefined && "target" in node && node.when === undefined;
    const possible = picked && !(bare && side === "parallel");
    const add = (kind: NewElement, key: TextKey) =>
      button(
        say,
        key,
        `add-${kind}`,
        () => editor.add(kind, side, blockType),
        possible && (kind !== "block" || blockType !== ""),
      );
    return h(
      "div",
      { class: "bar tools", role: "toolbar" },
      h(
        "fieldset",
        {},
        h("legend", {}, say("sideLegend")),
        ...kSides.map(([value, key]) =>
          h(
            "label",
            {},
            h("input", {
              type: "radio",
              name: "side",
              value,
              checked: side === value,
              onchange: () => {
                side = value;
                draw();
              },
            }),
            say(key),
          ),
        ),
      ),
      add("contact", "addContact"),
      add("compare", "addCompare"),
      select(
        "blockType",
        blockType,
        say("blockType"),
        editor.context.blocks.map((block) => [block.type, block.type]),
        (chosen) => (blockType = chosen),
      ),
      add("block", "addBlock"),
      button(say, "addOutput", "add-output", () => editor.addOutput(), picked),
      button(
        say,
        "selectGroup",
        "group",
        () => editor.selectGroup(),
        picked && enclosing(network, selection!) !== null,
      ),
      button(say, "delete", "remove", () => editor.remove(), picked),
      button(say, "undo", "undo", () => editor.undo(), editor.canUndo),
      button(say, "redo", "redo", () => editor.redo(), editor.canRedo),
    );
  }

  // The names that the selected node reads or writes and that nothing declares.
  function unknown(operands: Operand[]): string[] {
    const { project } = editor;
    const known = new Set(project.variables.map((v) => v.name.toLowerCase()));
    const missing = new Set(
      editor
        .errors()
        .filter((error) => error.code === "unknownName")
        .map((error) => error.detail?.toLowerCase()),
    );
    return [...new Set(operands)].filter(
      (operand): operand is string =>
        typeof operand === "string" &&
        isName(operand) &&
        !known.has(operand.toLowerCase()) &&
        missing.has(operand.toLowerCase()),
    );
  }

  function pins(say: Words, node: Block): Child[] {
    const type = editor.context.blocks.find((block) => block.type === node.type);
    if (type === undefined) return [];
    const power = (direction: PinInfo["direction"]) =>
      type.pins.find((pin) => pin.direction === direction && pin.type === "BOOL");
    const powered = power("in");
    return type.pins
      .filter((pin) => pin !== powered && pin !== power("out"))
      .map((pin) => {
        const key =
          Object.keys(node.pins).find((k) => k.toLowerCase() === pin.name.toLowerCase()) ??
          pin.name;
        const value = node.pins[key];
        const label = `${pin.name} · ${pin.type} · ${say(
          pin.direction === "in" ? "pinIn" : "pinOut",
        )}`;
        return h(
          "label",
          {},
          label,
          input(
            `pin:${pin.name}`,
            value === undefined ? "" : String(value),
            label,
            (typed) => {
              const next = { ...node.pins };
              const operand = parseOperand(typed);
              if (operand === undefined) delete next[key];
              else next[key] = operand;
              editor.change({ ...node, pins: next });
            },
            { list: "plc-names" },
          ),
        );
      });
  }

  function properties(say: Words, node: Node | undefined): Child[] {
    if (node === undefined) return [h("p", {}, say("hintSelect"))];
    const operand = (
      field: string,
      key: TextKey,
      value: Operand,
      told: (typed: string) => void,
    ) =>
      h(
        "label",
        {},
        say(key),
        input(field, String(value), say(key), told, { list: "plc-names" }),
      );
    const negated = (value: boolean | undefined) =>
      h(
        "label",
        { class: "line" },
        check("negated", value === true, (checked) => {
          const next: Record<string, unknown> = { ...node, negated: checked };
          if (!checked) delete next.negated;
          editor.change(next as unknown as Node);
        }),
        say("negated"),
      );
    const declare = (operands: Operand[]) =>
      unknown(operands).map((name) =>
        h(
          "button",
          { type: "button", "data-action": `declare-${name}`, onclick: () => editor.declare(name) },
          say("declare", { name }),
        ),
      );

    switch (node.kind) {
      case "contact":
        return [
          h("h3", {}, say("addContact")),
          operand("operand", "operand", node.operand, (typed) =>
            editor.change({ ...node, operand: typed.trim() }),
          ),
          negated(node.negated),
          ...declare([node.operand]),
        ];
      case "compare": {
        const side = (field: "left" | "right") => (typed: string) =>
          editor.change({ ...node, [field]: parseOperand(typed) ?? "" });
        return [
          h("h3", {}, say("addCompare")),
          operand("left", "left", node.left, side("left")),
          select(
            "op",
            node.op,
            say("comparison"),
            ["=", "<>", "<", "<=", ">", ">="].map((op) => [op, op]),
            (op) => editor.change({ ...node, op: op as typeof node.op }),
          ),
          operand("right", "right", node.right, side("right")),
          ...declare([node.left, node.right]),
        ];
      }
      case "block":
        return [
          h("h3", {}, node.type),
          h(
            "label",
            {},
            say("blockName"),
            input("name", node.name, say("blockName"), (name) =>
              editor.change({ ...node, name: name.trim() }),
            ),
          ),
          ...pins(say, node),
          ...declare(Object.values(node.pins)),
        ];
      case "series":
      case "parallel": {
        const wire = node.kind === "series" && node.items.length === 0;
        return [h("p", {}, say(wire ? "hintWire" : "hintGroup"))];
      }
      default:
        return [
          h("h3", {}, say("coilTitle")),
          select(
            "kind",
            node.kind,
            say("coilTitle"),
            [
              ["coil", say("coil")],
              ["set", say("coilSet")],
              ["reset", say("coilReset")],
            ],
            (kind) => {
              const next = { ...node, kind: kind as typeof node.kind };
              if (kind !== "coil") delete next.negated;
              editor.change(next);
            },
          ),
          operand("target", "target", node.target, (typed) =>
            editor.change({ ...node, target: typed.trim() }),
          ),
          node.kind === "coil" ? negated(node.negated) : null,
          ...declare([node.target]),
          h("p", {}, say("hintCoil")),
        ];
    }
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
    return {
      selected(path: Path) {
        if (mine === null) return false;
        const first = mine.path[mine.path.length - 1];
        if (mine.to === undefined || typeof first !== "number") {
          return within(pathText(path), pathText(mine.path));
        }
        const place = mine.path.slice(0, -1);
        for (let i = first; i <= mine.to; i++) {
          if (within(pathText(path), pathText([...place, i]))) return true;
        }
        return false;
      },
      wrong: (path) => wrong.has(pathText(path)),
      address: (operand) =>
        project.variables.find((v) => v.name.toLowerCase() === operand.toLowerCase())?.address ??
        "",
      pick: (path, range) => editor.select(network, path, range),
    };
  }

  function networks(say: Words, errors: ProjectError[]): HTMLElement {
    const list = editor.project.programs[editor.program]!.networks;
    const small = (key: TextKey, action: string, press: () => void, enabled = true) =>
      button(say, key, action, press, enabled);
    return h(
      "div",
      { class: "networks" },
      ...list.map((network, i) => {
        const drawing = layout(network, kMinWidth);
        const boxes = drawing.boxes.map((box) => pathText(box.path));
        return h(
          "article",
          { "data-network": i },
          h(
            "div",
            { class: "bar" },
            h("h3", {}, say("network", { number: i + 1 })),
            input(
              "comment",
              network.comment ?? "",
              say("comment"),
              (comment) => editor.commentNetwork(i, comment),
              { placeholder: say("comment") },
            ),
            small("moveUp", "network-up", () => editor.moveNetwork(i, -1), i > 0),
            small("moveDown", "network-down", () => editor.moveNetwork(i, 1), i < list.length - 1),
            small("delete", "network-remove", () => editor.removeNetwork(i)),
          ),
          h("div", { class: "drawing" }, drawNetwork(drawing, marks(i, errors, boxes))),
        );
      }),
      button(say, "addNetwork", "add-network", () => editor.addNetwork()),
    );
  }

  function variables(say: Words): HTMLElement {
    const heads: TextKey[] = ["name", "type", "address", "initial", "retain", "comment"];
    const row = (variable: Variable, i: number) => {
      const change = (patch: Partial<Variable>) => editor.changeVariable(i, patch);
      const addressed = variable.address !== undefined;
      const initial = variable.initial === undefined ? "" : String(variable.initial);
      return h(
        "tr",
        { "data-variable": i },
        h("td", {}, input("v-name", variable.name, say("name"), (v) => change({ name: v.trim() }))),
        h(
          "td",
          {},
          select(
            "v-type",
            variable.type,
            say("type"),
            kTypes.map((type) => [type, type]),
            (type) => change({ type: type as VariableType }),
            addressed, // the type of a point follows its address
          ),
        ),
        h(
          "td",
          {},
          input("v-address", variable.address ?? "", say("address"), (typed) =>
            change({ address: typed.trim().toUpperCase() }),
          ),
        ),
        h(
          "td",
          {},
          input(
            "v-initial",
            initial,
            say("initial"),
            // The editor refuses a text.
            (typed) => change({ initial: initialOf(typed, variable.type) as Variable["initial"] }),
            { disabled: addressed },
          ),
        ),
        h(
          "td",
          {},
          h("input", {
            type: "checkbox",
            "data-field": "v-retain",
            "aria-label": say("retain"),
            checked: variable.retain === true,
            disabled: addressed,
            onchange: (event: Event) =>
              change({ retain: (event.target as HTMLInputElement).checked }),
          }),
        ),
        h(
          "td",
          {},
          input("v-comment", variable.comment ?? "", say("comment"), (comment) =>
            change({ comment }),
          ),
        ),
        h(
          "td",
          {},
          button(say, "delete", "remove-variable", () => editor.removeVariable(i)),
        ),
      );
    };
    return h(
      "div",
      { class: "variables" },
      h("h3", {}, say("variables")),
      h(
        "table",
        {},
        h("thead", {}, h("tr", {}, ...heads.map((key) => h("th", {}, say(key))), h("th"))),
        h("tbody", {}, ...editor.project.variables.map(row)),
      ),
      button(say, "addVariable", "add-variable", () => editor.addVariable()),
    );
  }

  // Shows the place of an error.
  function show(error: ProjectError): void {
    const program = editor.project.programs.findIndex((p) => p.name === error.program);
    if (program < 0 || error.network === undefined) return;
    editor.selectProgram(program);
    const network = editor.project.programs[program]!.networks[error.network]!;
    const drawing = layout(network, kMinWidth);
    const boxes = drawing.boxes.map((box) => pathText(box.path));
    const found = innermost(boxes, error.at);
    const box = drawing.boxes.find((b) => pathText(b.path) === found);
    if (box !== undefined) editor.select(error.network, box.path);
  }

  function errorList(say: Words, errors: ProjectError[]): HTMLElement {
    const where = (error: ProjectError) =>
      error.program === undefined
        ? error.at
        : `${error.program}, ${say("network", { number: (error.network ?? 0) + 1 })}`;
    return h(
      "div",
      { class: "errors" },
      h("h3", {}, say(errors.length === 0 ? "noError" : "errorTitle", { count: errors.length })),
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
    const { selection } = editor;
    const kept = warning();
    return h(
      "div",
      {},
      h("p", { class: "draft warning" }, kept === null ? "" : say(kept)),
      h("p", {}, say("draftOnly")),
      programs(say),
      toolbar(say),
      // Always there, so that nothing moves under the pointer when it speaks.
      h(
        "p",
        { class: "refused warning", role: "alert" },
        editor.refused === null ? "" : errorText(language, editor.refused),
      ),
      h(
        "div",
        { class: "columns" },
        networks(say, errors),
        h(
          "aside",
          {
            class: "panel",
            // Another place has its own fields.
            "data-key":
              selection === null
                ? "none"
                : `${editor.program}/${selection.network}/${pathText(selection.path)}`,
          },
          ...properties(say, editor.node()),
        ),
      ),
      errorList(say, errors),
      variables(say),
      names(),
    );
  }

  // Heard on the whole page: the element that had the focus may be gone after a change.
  const keys = (event: KeyboardEvent) => {
    // In a field, the keys edit its text. A view that is not on screen hears nothing.
    const field = event.target as Element;
    if (!element.isConnected || field.matches("input, select, textarea")) return;
    const letter = event.ctrlKey || event.metaKey ? event.key.toLowerCase() : "";
    if (event.key === "Delete") editor.remove();
    else if (letter === "z" && !event.shiftKey) editor.undo();
    else if (letter === "y" || letter === "z") editor.redo();
    else return;
    event.preventDefault();
  };
  document.addEventListener("keydown", keys);

  return {
    element,
    draw(wanted) {
      language = wanted;
      draw();
    },
    close: () => document.removeEventListener("keydown", keys),
  };
}

// The box that holds a place of a network, as the compiler writes it; the innermost one.
function innermost(boxes: string[], at: string): string {
  return boxes
    .filter((box) => within(at, box))
    .reduce((best, box) => (box.length > best.length ? box : best), "");
}

// What is typed as an initial value.
function initialOf(typed: string, type: VariableType): Operand | undefined {
  const value = parseOperand(typed);
  if (type === "BOOL" && (value === 0 || value === 1)) return value === 1;
  return value;
}
