// What the live view asks the board about a chart, and what the answers mean on its
// drawing. The times of the steps and the edges are not in what the board gives: a
// condition that hangs on them is not shown as true.
import { flatten } from "../compiler/grafcet.ts";
import { isFault, parseCondition, usesOf } from "../model/condition.ts";
import type { Expression } from "../model/condition.ts";
import type { Action, Part } from "../model/project.ts";
import { compared } from "../ladder/watch.ts";
import type { Reading } from "../ladder/watch.ts";

// The operands to watch, the steps first: they matter most if the board cannot give all.
export function chartOperands(chart: Part[]): string[] {
  const { steps, links } = flatten(chart);
  const actions = steps.flatMap(({ step }) => step.actions ?? []);
  const conditions = [
    ...links.map((link) => link.condition),
    ...actions.map((action) => (action.kind === "continuous" ? (action.when ?? "") : "")),
  ];
  const read = conditions.flatMap((condition) => {
    const tree = parseCondition(condition);
    if (isFault(tree)) return [];
    const uses = usesOf(tree);
    return [...uses.booleans, ...uses.values, ...uses.steps.map((step) => `X${step}`)];
  });
  return [
    ...steps.map(({ step }) => `X${step.number}`),
    ...read,
    ...actions.flatMap((action) =>
      action.kind === "call"
        ? Object.values(action.pins).filter((pin): pin is string => typeof pin === "string")
        : [action.target],
    ),
  ];
}

// The value of a condition, or undefined if what is known does not settle it.
export function holds(node: Expression, read: Reading): boolean | undefined {
  switch (node.kind) {
    case "constant":
      return node.value;
    case "operand": {
      const value = read(node.name);
      return value === undefined ? undefined : Boolean(value);
    }
    case "not": {
      const value = holds(node.of, read);
      return value === undefined ? undefined : !value;
    }
    case "and":
    case "or": {
      // One false item settles an AND, one true item an OR.
      const settling = node.kind === "or";
      const values = node.items.map((item) => holds(item, read));
      if (values.includes(settling)) return settling;
      return values.includes(undefined) ? undefined : !settling;
    }
    case "xor": {
      const values = node.items.map((item) => holds(item, read));
      if (values.includes(undefined)) return undefined;
      return values.filter(Boolean).length % 2 === 1;
    }
    case "rise":
    case "fall":
      return undefined;
    case "delay":
      return read(`X${node.step}`) === false ? false : undefined;
    case "compare": {
      const left = read(node.left.operand);
      const right = read(node.right.operand);
      if (left === undefined || right === undefined) return undefined;
      return compared(node.op, Number(left), Number(right));
    }
  }
}

// lit: an active step, a true condition, an action that acts. enabled: a transition whose
// steps are all active. unknown: a step whose value the board does not give.
export interface Shown {
  lit: boolean;
  enabled: boolean;
  unknown: boolean;
}

const shown = (lit: boolean, enabled = false, unknown = false): Shown => ({
  lit,
  enabled,
  unknown,
});

// A condition as read, or undefined if it cannot be.
function treeOf(condition: string): Expression | undefined {
  const tree = parseCondition(condition);
  return isFault(tree) ? undefined : tree;
}

// What a chart asks for at each answer of the board: read once, as a chart never changes.
function prepare(chart: Part[]) {
  const { steps, links } = flatten(chart);
  return {
    steps: steps.map(({ step, at }) => ({
      number: step.number,
      at,
      actions: (step.actions ?? []).map((action) => ({
        action,
        when:
          action.kind === "continuous" && action.when !== undefined
            ? treeOf(action.when)
            : undefined,
      })),
    })),
    transitions: links.map(({ from, condition, at }) => ({
      from,
      tree: treeOf(condition),
      at: at.slice(0, -".condition".length),
    })),
  };
}

const kPrepared = new WeakMap<Part[], ReturnType<typeof prepare>>();

// True if an action of an active step is seen to act. What a deactivation does is not
// done while the step is active; a condition not known to be false is not held against an
// action whose target holds what it writes.
function acts(action: Action, when: Expression | undefined, read: Reading): boolean {
  // A box acts while its step is active, unless it waits for the step to be left.
  if (action.kind === "call") return action.on !== "deactivation";
  if (action.kind !== "continuous" && action.on === "deactivation") return false;
  if (when !== undefined && holds(when, read) === false) return false;
  return read(action.target) === (action.kind !== "reset");
}

// What to show on the parts and actions of a chart, by the text of their paths.
export function chartState(chart: Part[], read: Reading): Map<string, Shown> {
  const prepared = kPrepared.get(chart) ?? prepare(chart);
  kPrepared.set(chart, prepared);
  const active = (step: number) => read(`X${step}`) === true;
  const state = new Map<string, Shown>();
  for (const { number, at, actions } of prepared.steps) {
    const on = active(number);
    state.set(at, shown(on, false, read(`X${number}`) === undefined));
    actions.forEach(({ action, when }, i) => {
      state.set(`${at}.actions[${i}]`, shown(on && acts(action, when, read)));
    });
  }
  for (const { from, tree, at } of prepared.transitions) {
    const lit = tree !== undefined && holds(tree, read) === true;
    state.set(at, shown(lit, from.length > 0 && from.every(active)));
  }
  return state;
}

// Shows the values of the board on a drawn chart, or takes them away.
export function paintChart(root: Element, chart: Part[], read: Reading | null): void {
  const state = read === null ? null : chartState(chart, read);
  for (const box of root.querySelectorAll<SVGElement>(".chart g.box")) {
    const found = state?.get(box.dataset.path!);
    box.classList.toggle("lit", found?.lit === true);
    box.classList.toggle("enabled", found?.enabled === true);
    box.classList.toggle("unknown", found?.unknown === true);
  }
}
