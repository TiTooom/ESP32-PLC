// The small form that opens on an element or a coil, to type its names. Each field
// changes the program as soon as it is left: nothing typed is lost by clicking elsewhere.
import type { PinInfo } from "../compiler/catalog.ts";
import { isName } from "../model/project.ts";
import type { Block, Operand, VariableType } from "../model/project.ts";
import { helpButton } from "../ui/help.ts";
import type { Topic } from "../ui/help_text.ts";
import type { TextKey } from "../ui/text.ts";
import { h } from "./dom.ts";
import type { Child } from "./dom.ts";
import { parseOperand } from "./edit.ts";
import type { Node } from "./edit.ts";
import type { Editor } from "./editor.ts";
import { check, field, select } from "./fields.ts";
import type { Words } from "./fields.ts";

// A name a node reads or writes, and the type that a new variable of it would take.
export type Used = [operand: Operand, type: VariableType];

// Buttons that declare the names that nothing declares, in a place that stays, so that a
// button appearing moves no field.
export function declarations(say: Words, editor: Editor, used: Used[]): HTMLElement {
  const missing = new Set(
    editor
      .errors()
      .filter((error) => error.code === "unknownName")
      .map((error) => error.detail?.toLowerCase()),
  );
  const known = new Set(editor.project.variables.map((v) => v.name.toLowerCase()));
  const offered = new Map<string, VariableType>();
  for (const [operand, type] of used) {
    if (typeof operand !== "string" || !isName(operand)) continue;
    const lower = operand.toLowerCase();
    if (!known.has(lower) && missing.has(lower)) offered.set(operand, type);
  }
  const buttons = [...offered].map(([name, type]) =>
    h(
      "button",
      {
        type: "button",
        class: "declare",
        "data-action": `declare-${name}`,
        // A button is never reused for another name, even in the middle of a click.
        "data-key": name,
        onclick: () => editor.declare(name, type),
      },
      say("declare", { name, type }),
    ),
  );
  return h("div", { class: "declares" }, ...buttons);
}

function blockFields(say: Words, editor: Editor, node: Block): [Child[], Used[]] {
  const type = editor
    .blockTypes()
    .find((block) => block.type.toLowerCase() === node.type.toLowerCase());
  const name = field("name", node.name, say("blockName"), (typed) =>
    editor.change({ ...node, name: typed.trim() }),
  );
  const fields: Child[] = [h("label", {}, say("blockName"), name)];
  const used: Used[] = [];
  // An action takes no power into a pin.
  const power = (direction: PinInfo["direction"]) =>
    type?.action === true
      ? undefined
      : type?.pins.find((pin) => pin.direction === direction && pin.type === "BOOL");
  for (const pin of type?.pins ?? []) {
    if (pin === power("in") || pin === power("out") || pin.type === "STRING") continue;
    const key =
      Object.keys(node.pins).find((k) => k.toLowerCase() === pin.name.toLowerCase()) ??
      pin.name;
    const value = node.pins[key];
    if (value !== undefined) used.push([value, pin.type]);
    const label = `${pin.name} · ${pin.type} · ${say(pin.direction === "in" ? "pinIn" : "pinOut")}`;
    const input = field(
      `pin:${pin.name}`,
      value === undefined ? "" : String(value),
      label,
      (typed) => {
        const pins = { ...node.pins };
        const operand = parseOperand(typed);
        if (operand === undefined) delete pins[key];
        else pins[key] = operand;
        editor.change({ ...node, pins });
      },
      { list: "plc-names" },
    );
    fields.push(h("label", {}, label, input));
  }
  return [fields, used];
}

// The fields of a node, or null if it has nothing to type.
function fieldsOf(say: Words, editor: Editor, node: Node): [Child[], Used[]] | null {
  const operand = (name: string, key: TextKey, value: Operand, told: (typed: string) => void) =>
    h(
      "label",
      {},
      say(key),
      field(name, String(value), say(key), told, { list: "plc-names" }),
    );
  const negated = (value: boolean | undefined) =>
    h(
      "label",
      { class: "line" },
      check("negated", value === true, say("negated"), (checked) => {
        const next: Record<string, unknown> = { ...node, negated: checked };
        if (!checked) delete next.negated;
        editor.change(next as unknown as Node);
      }),
      say("negated"),
    );

  switch (node.kind) {
    case "contact":
      return [
        [
          operand("operand", "operand", node.operand, (typed) =>
            editor.change({ ...node, operand: typed.trim() }),
          ),
          negated(node.negated),
        ],
        [[node.operand, "BOOL"]],
      ];
    case "compare": {
      const side = (name: "left" | "right") => (typed: string) =>
        editor.change({ ...node, [name]: parseOperand(typed) ?? "" });
      const compared = (value: Operand): Used => [value, "INT"];
      return [
        [
          operand("left", "left", node.left, side("left")),
          select(
            "op",
            node.op,
            say("comparison"),
            ["=", "<>", "<", "<=", ">", ">="].map((op) => [op, op]),
            (op) => editor.change({ ...node, op: op as typeof node.op }),
          ),
          operand("right", "right", node.right, side("right")),
        ],
        [compared(node.left), compared(node.right)],
      ];
    }
    case "block":
      return blockFields(say, editor, node);
    case "series":
    case "parallel":
      return null;
    default:
      return [
        [
          operand("target", "target", node.target, (typed) =>
            editor.change({ ...node, target: typed.trim() }),
          ),
          select(
            "kind",
            node.kind,
            say("toolCoil"),
            [
              ["coil", say("toolCoil")],
              ["set", say("toolSet")],
              ["reset", say("toolReset")],
            ],
            (kind) => {
              const next = { ...node, kind: kind as typeof node.kind };
              if (kind !== "coil") delete next.negated;
              editor.change(next);
            },
          ),
          node.kind === "coil" ? negated(node.negated) : null,
        ],
        [[node.target, "BOOL"]],
      ];
  }
}

// at: where the element is, in its drawing. close: by the button or the Enter key.
export function form(
  say: Words,
  at: { x: number; y: number; key: string },
  close: () => void,
  topic: Topic,
  content: Child[],
): HTMLElement {
  return h(
    "form",
    {
      class: "popover",
      // Placed once on screen: the policy of the page refuses style attributes.
      "data-x": at.x,
      "data-y": at.y,
      "data-key": at.key,
      onsubmit: (event: Event) => {
        event.preventDefault();
        close();
      },
    },
    ...content,
    h(
      "div",
      { class: "foot" },
      // First the button that closes: Enter in a field presses the first of the form.
      h("button", { type: "submit", class: "ok", "data-action": "close" }, say("ok")),
      helpButton(topic),
    ),
  );
}

export function popover(
  say: Words,
  editor: Editor,
  at: { x: number; y: number; key: string },
  close: () => void,
): HTMLElement | null {
  const node = editor.node();
  const fields = node === undefined ? null : fieldsOf(say, editor, node);
  if (fields === null) return null;
  const [shown, used] = fields;
  const kind = node!.kind;
  const topic =
    kind === "block" ? "blocks" : kind === "contact" || kind === "compare" ? "operands" : "coils";
  return form(say, at, close, topic, [...shown, declarations(say, editor, used)]);
}
