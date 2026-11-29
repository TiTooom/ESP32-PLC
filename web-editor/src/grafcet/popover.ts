// The small form that opens on a part of a chart or on an action. As in the ladder, each
// field changes the program as soon as it is left.
import { isFault, parseCondition, stepOf, usesOf } from "../model/condition.ts";
import { isName } from "../model/project.ts";
import type { Action, CallAction, Step, VariableType } from "../model/project.ts";
import { parseOperand } from "../ladder/edit.ts";
import { h } from "../ladder/dom.ts";
import type { Child } from "../ladder/dom.ts";
import type { Editor } from "../ladder/editor.ts";
import { check, field, select } from "../ladder/fields.ts";
import type { Words } from "../ladder/fields.ts";
import { declarations, form } from "../ladder/popover.ts";
import type { Used } from "../ladder/popover.ts";
import { stepsInScope } from "./edit.ts";
import type { ChartNode } from "./edit.ts";

// The names a condition uses that could be declared.
function usedBy(condition: string): Used[] {
  const tree = parseCondition(condition);
  if (isFault(tree)) return [];
  const { booleans, values } = usesOf(tree);
  const wanted = (type: VariableType) => (name: string): Used[] =>
    isName(name) && stepOf(name) === null ? [[name, type]] : [];
  return [...booleans.flatMap(wanted("BOOL")), ...values.flatMap(wanted("INT"))];
}

const text = (
  name: string,
  label: string,
  value: string,
  told: (typed: string) => void,
  more: Record<string, string> = {},
) => h("label", {}, label, field(name, value, label, told, more));

function stepFields(say: Words, editor: Editor, node: Step): Child[] {
  return [
    text("number", say("stepNumber"), String(node.number), (typed) => {
      const number = /^\s*[0-9]+\s*$/.test(typed) ? Number(typed) : NaN;
      editor.changePart({ ...node, number });
    }),
    h(
      "label",
      { class: "line" },
      check("initial", node.initial === true, say("initialStep"), (checked) => {
        const next: Step = { ...node, initial: true };
        if (!checked) delete next.initial;
        editor.changePart(next);
      }),
      say("initialStep"),
    ),
  ];
}

// What an action does: write a variable, or run a code box if the project has one.
function kindOf(say: Words, editor: Editor, node: Action): HTMLElement {
  const [box] = editor.project.boxes ?? [];
  const options: [string, string][] = [
    ["continuous", say("actionContinuous")],
    ["set", say("actionSet")],
    ["reset", say("actionReset")],
  ];
  if (box !== undefined || node.kind === "call") {
    options.push(["call", say("actionCall")]);
  }
  return select("actionKind", node.kind, say("actionKind"), options, (chosen) => {
    if (chosen === "call") {
      if (box === undefined) return;
      const name = editor.freeName(box.name);
      editor.changePart({ kind: "call", type: box.name, name, pins: {} });
      return;
    }
    const target = node.kind === "call" ? "" : node.target;
    const former = node.kind === "set" || node.kind === "reset" ? node.on : undefined;
    editor.changePart(
      chosen === "continuous"
        ? { kind: "continuous", target }
        : { kind: chosen as "set" | "reset", target, on: former ?? "activation" },
    );
  });
}

function callFields(say: Words, editor: Editor, node: CallAction): [Child[], Used[]] {
  const type = editor
    .blockTypes()
    .find((block) => block.type.toLowerCase() === node.type.toLowerCase());
  const boxes = (editor.project.boxes ?? []).map((box) => box.name);
  const called = type?.type ?? node.type;
  // A call whose box is gone still shows its name.
  if (!boxes.includes(called)) boxes.unshift(called);
  const fields: Child[] = [
    kindOf(say, editor, node),
    h(
      "label",
      {},
      say("boxType"),
      select(
        "boxType",
        called,
        say("boxType"),
        boxes.map((name) => [name, name]),
        // Another box has other pins.
        (chosen) => editor.changePart({ ...node, type: chosen, pins: {} }),
      ),
    ),
    text("name", say("blockName"), node.name, (typed) =>
      editor.changePart({ ...node, name: typed.trim() }),
    ),
    select(
      "callOn",
      node.on ?? "",
      say("actionOn"),
      [
        ["", say("actionContinuous")],
        ["activation", say("onActivation")],
        ["deactivation", say("onDeactivation")],
      ],
      (chosen) => {
        const next: CallAction = { ...node, on: chosen as CallAction["on"] };
        if (chosen === "") delete next.on;
        editor.changePart(next);
      },
    ),
  ];
  const used: Used[] = [];
  for (const pin of type?.pins ?? []) {
    if (pin.type === "STRING") continue;
    const key =
      Object.keys(node.pins).find((k) => k.toLowerCase() === pin.name.toLowerCase()) ??
      pin.name;
    const value = node.pins[key];
    if (value !== undefined) used.push([value, pin.type]);
    const way = say(pin.direction === "in" ? "pinIn" : "pinOut");
    fields.push(
      text(
        `pin:${pin.name}`,
        `${pin.name} · ${pin.type} · ${way}`,
        value === undefined ? "" : String(value),
        (typed) => {
          const pins = { ...node.pins };
          const operand = parseOperand(typed);
          if (operand === undefined) delete pins[key];
          else pins[key] = operand;
          editor.changePart({ ...node, pins });
        },
        { list: "plc-names" },
      ),
    );
  }
  return [fields, used];
}

function actionFields(
  say: Words,
  editor: Editor,
  node: Exclude<Action, { kind: "call" }>,
): [Child[], Used[]] {
  const kind = kindOf(say, editor, node);
  const target = text(
    "target",
    say("target"),
    node.target,
    (typed) => editor.changePart({ ...node, target: typed.trim() }),
    { list: "plc-names" },
  );
  const used: Used[] = [[node.target, "BOOL"]];
  if (node.kind !== "continuous") {
    const on = select(
      "actionOn",
      node.on,
      say("actionOn"),
      [
        ["activation", say("onActivation")],
        ["deactivation", say("onDeactivation")],
      ],
      (chosen) => editor.changePart({ ...node, on: chosen as typeof node.on }),
    );
    return [[kind, target, on], used];
  }
  const condition = text(
    "when",
    say("actionWhen"),
    node.when ?? "",
    (typed) => {
      const next = { ...node, when: typed.trim() };
      if (next.when === "") delete (next as { when?: string }).when;
      editor.changePart(next);
    },
    { list: "plc-names" },
  );
  return [[kind, target, condition], [...used, ...usedBy(node.when ?? "")]];
}

function fieldsOf(say: Words, editor: Editor, node: ChartNode): [Child[], Used[]] | null {
  switch (node.kind) {
    case "step":
      return [stepFields(say, editor, node), []];
    case "transition":
      return [
        [
          text(
            "condition",
            say("condition"),
            node.condition,
            (typed) => editor.changePart({ ...node, condition: typed.trim() }),
            { list: "plc-names" },
          ),
          h("p", { class: "examples" }, say("conditionExamples")),
        ],
        usedBy(node.condition),
      ];
    case "jump": {
      const { programs } = editor.project;
      const program = programs[editor.program]!;
      const steps =
        program.language === "grafcet" ? stepsInScope(program.chart, editor.part!) : [];
      const numbers = [...new Set([...steps.map((step) => step.number), node.step])];
      return [
        [
          h(
            "label",
            {},
            say("jumpTarget"),
            select(
              "jump",
              String(node.step),
              say("jumpTarget"),
              numbers.map((number) => [String(number), `X${number}`]),
              (chosen) => editor.changePart({ ...node, step: Number(chosen) }),
            ),
          ),
        ],
        [],
      ];
    }
    case "choice":
    case "parallel":
      return null;
    case "call":
      return callFields(say, editor, node);
    default:
      return actionFields(say, editor, node);
  }
}

export function chartPopover(
  say: Words,
  editor: Editor,
  at: { x: number; y: number; key: string },
  close: () => void,
): HTMLElement | null {
  const node = editor.partNode();
  const fields = node === undefined ? null : fieldsOf(say, editor, node);
  if (fields === null) return null;
  const [shown, used] = fields;
  const kind = node!.kind;
  const topic =
    kind === "step"
      ? "step"
      : kind === "transition"
        ? "conditions"
        : kind === "jump"
          ? "grafcet"
          : "actions";
  return form(say, at, close, topic, [...shown, declarations(say, editor, used)]);
}
