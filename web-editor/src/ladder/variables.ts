// The page of the variables.
import type { Access, Operand, Variable, VariableType } from "../model/project.ts";
import { helpButton } from "../ui/help.ts";
import type { TextKey } from "../ui/text.ts";
import { h } from "./dom.ts";
import { parseOperand } from "./edit.ts";
import type { Editor } from "./editor.ts";
import { check, field, select } from "./fields.ts";
import type { Words } from "./fields.ts";
import { icon } from "./icons.ts";

const kTypes: VariableType[] = ["BOOL", "INT", "DINT", "REAL", "TIME"];

// What is typed as an initial value.
function initialOf(typed: string, type: VariableType): Operand | undefined {
  const value = parseOperand(typed);
  if (type === "BOOL" && (value === 0 || value === 1)) return value === 1;
  return value;
}

export function variables(say: Words, editor: Editor): HTMLElement {
  const heads: TextKey[] = [
    "name",
    "type",
    "address",
    "initial",
    "retain",
    "access",
    "comment",
  ];
  const row = (variable: Variable, i: number) => {
    const change = (patch: Partial<Variable>) => editor.changeVariable(i, patch);
    const addressed = variable.address !== undefined;
    const initial = variable.initial === undefined ? "" : String(variable.initial);
    const input = variable.address?.startsWith("%I") === true;
    const cells = [
      field("v-name", variable.name, say("name"), (v) => change({ name: v.trim() })),
      select(
        "v-type",
        variable.type,
        say("type"),
        kTypes.map((type) => [type, type]),
        (type) => change({ type: type as VariableType }),
        addressed, // the type of a point follows its address
      ),
      field("v-address", variable.address ?? "", say("address"), (typed) =>
        change({ address: typed.trim().toUpperCase() }),
      ),
      field(
        "v-initial",
        initial,
        say("initial"),
        // The editor refuses a text.
        (typed) => change({ initial: initialOf(typed, variable.type) as Variable["initial"] }),
        { disabled: addressed },
      ),
      check(
        "v-retain",
        variable.retain === true,
        say("retain"),
        (retain) => change({ retain }),
        addressed,
      ),
      select(
        "v-access",
        variable.access ?? "internal",
        say("access"),
        [
          ["internal", say("accessNone")],
          ["read", say("accessRead")],
          ["readwrite", say("accessWrite"), input],
        ],
        (access) => change({ access: access as Access }),
      ),
      field(
        "v-comment",
        variable.comment ?? "",
        say("comment"),
        (comment) => change({ comment }),
        { maxlength: "1000" },
      ),
      h(
        "button",
        {
          type: "button",
          "data-action": "remove-variable",
          title: say("delete"),
          "aria-label": say("delete"),
          onclick: () => editor.removeVariable(i),
        },
        icon("close"),
      ),
    ];
    return h("tr", { "data-variable": i }, ...cells.map((cell) => h("td", {}, cell)));
  };
  return h(
    "div",
    { class: "variables" },
    h(
      "table",
      {},
      h("thead", {}, h("tr", {}, ...heads.map((key) => h("th", {}, say(key))), h("th"))),
      h("tbody", {}, ...editor.project.variables.map(row)),
    ),
    h(
      "button",
      { type: "button", "data-action": "add-variable", onclick: () => editor.addVariable() },
      icon("add"),
      say("addVariable"),
    ),
    " ",
    helpButton("variables"),
  );
}
