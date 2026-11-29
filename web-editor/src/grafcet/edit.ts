// The changes of the editor on a chart. Each gives a new chart and leaves the former one as
// it was. A change that would break the order of the parts is refused: steps and
// transitions keep alternating, and branches keep beginning and ending as they must.
import { kMaxActions } from "../model/project.ts";
import type { Action, Part, Step } from "../model/project.ts";
import { chartFaults } from "../model/project_check.ts";
import type { ErrorCode } from "../model/project_check.ts";

// The way to a part or an action of a chart, such as ["chart", 1, "branches", 0, 2].
export type ChartPath = readonly (string | number)[];

export type ChartTool = "step" | "choice" | "parallel" | "jump" | "action";

export const kChartTools: readonly ChartTool[] = [
  "step",
  "choice",
  "parallel",
  "jump",
  "action",
];

// A place a tool may go: on a part, or on the link that follows it.
export interface Target {
  path: ChartPath;
  place: "after" | "on";
}

export interface ChartEdit {
  chart: Part[];
  selection: ChartPath | null; // what to select after the change
}

export type ChartNode = Part | Action;

export function nodeIn(chart: Part[], path: ChartPath): ChartNode | undefined {
  let value: unknown = { chart };
  for (const step of path) {
    if (typeof value !== "object" || value === null || !Object.hasOwn(value, step)) {
      return undefined;
    }
    value = (value as Record<string | number, unknown>)[step];
  }
  return typeof value === "object" && value !== null && "kind" in value
    ? (value as ChartNode)
    : undefined;
}

// A copy of a value with one place of it replaced.
function set<T>(value: T, path: ChartPath, next: unknown): T {
  if (path.length === 0) return next as T;
  const [head, ...rest] = path;
  const copy: any = Array.isArray(value) ? [...value] : { ...(value as object) };
  copy[head!] = set(copy[head!], rest, next);
  return copy;
}

export const replaceIn = (chart: Part[], path: ChartPath, node: ChartNode): Part[] =>
  set({ chart }, path, node).chart;

// The sequence that holds the part of a path, and the index of the part in it.
function placed(chart: Part[], path: ChartPath) {
  const at = path.slice(0, -1);
  const index = path.at(-1) as number;
  let parts: unknown = { chart };
  for (const step of at) parts = (parts as Record<string | number, unknown>)?.[step];
  return { at, index, parts: parts as Part[] };
}

// The chart with `count` parts of a sequence replaced.
function splice(
  chart: Part[],
  at: ChartPath,
  index: number,
  count: number,
  ...added: Part[]
): Part[] {
  let parts: any = { chart };
  for (const step of at) parts = parts[step];
  const next = [...(parts as Part[])];
  next.splice(index, count, ...added);
  return set({ chart }, at, next).chart;
}

// The steps a jump at this place may lead to: those of its branch running with others, or
// those outside every such branch. In the order of the chart.
export function stepsInScope(chart: Part[], path: ChartPath): Step[] {
  const wanted: string[] = [""];
  let node: any = { chart };
  let here = "";
  path.forEach((step, i) => {
    node = node?.[step];
    if (node?.kind === "parallel") here = path.slice(0, i + 3).join(".");
  });
  wanted[0] = here;
  const found: Step[] = [];
  const walk = (parts: Part[], at: ChartPath, scope: string) => {
    parts.forEach((part, i) => {
      if (part.kind === "step" && scope === wanted[0]) found.push(part);
      if (part.kind !== "choice" && part.kind !== "parallel") return;
      part.branches.forEach((branch, j) => {
        const place = [...at, i, "branches", j];
        walk(branch, place, part.kind === "parallel" ? place.join(".") : scope);
      });
    });
  };
  walk(chart, ["chart"], "");
  return found;
}

const transition = (): Part => ({ kind: "transition", condition: "" });

function jumpFrom(chart: Part[], path: ChartPath): Part {
  const steps = stepsInScope(chart, path);
  const target = steps.find((step) => step.initial === true) ?? steps[0];
  return { kind: "jump", step: target?.number ?? 0 };
}

// The change a tool makes, before its order is judged. fresh: gives a free step number.
function changed(
  chart: Part[],
  tool: ChartTool,
  { path, place }: Target,
  fresh: () => number,
): ChartEdit | null {
  const step = (): Step => ({ kind: "step", number: fresh() });
  if (path.length === 1) {
    if (tool !== "step" || chart.length > 0) return null;
    return { chart: [{ ...step(), initial: true }], selection: ["chart", 0] };
  }
  const node = nodeIn(chart, path);
  if (node === undefined) return null;
  const { at, index, parts } = placed(chart, path);
  const wanted = tool === "step" || tool === "jump" ? "after" : "on";
  if (place !== wanted) return null;

  switch (tool) {
    case "step": {
      if (node.kind === "jump") return null;
      // After a step comes a transition first, after a transition a step.
      const first = node.kind === "step" || node.kind === "parallel";
      const pair = first ? [transition(), step()] : [step(), transition()];
      return {
        chart: splice(chart, at, index + 1, 0, ...pair),
        selection: [...at, index + (first ? 1 : 2)],
      };
    }
    case "jump": {
      if (index !== parts.length - 1) return null;
      if (node.kind === "step") {
        const jump = jumpFrom(chart, path);
        return {
          chart: splice(chart, at, index + 1, 0, transition(), jump),
          selection: [...at, index + 1],
        };
      }
      if (node.kind !== "transition") return null;
      return {
        chart: splice(chart, at, index + 1, 0, jumpFrom(chart, path)),
        selection: [...at, index + 1],
      };
    }
    case "action": {
      if (node.kind !== "step") return null;
      const actions = node.actions ?? [];
      if (actions.length >= kMaxActions) return null;
      const action: Action = { kind: "continuous", target: "" };
      return {
        chart: replaceIn(chart, path, { ...node, actions: [...actions, action] }),
        selection: [...path, "actions", actions.length],
      };
    }
    case "parallel": {
      if (node.kind === "parallel") {
        return {
          chart: replaceIn(chart, path, { ...node, branches: [...node.branches, [step()]] }),
          selection: [...path, "branches", node.branches.length, 0],
        };
      }
      if (node.kind !== "step") return null;
      const together: Part = { kind: "parallel", branches: [[node], [step()]] };
      const meet = index === parts.length - 1 ? [transition(), step()] : [];
      return {
        chart: splice(chart, at, index, 1, together, ...meet),
        selection: [...path, "branches", 1, 0],
      };
    }
    default: {
      // One more way for a choice, from its bar or from the head of one of its ways.
      const holder = at.length > 2 ? nodeIn(chart, at.slice(0, -2)) : undefined;
      const choice =
        node.kind === "choice"
          ? { node, path }
          : holder?.kind === "choice" && index === 0
            ? { node: holder, path: at.slice(0, -2) }
            : null;
      if (choice !== null) {
        const { branches } = choice.node;
        // A choice that has nothing after it takes a way that goes elsewhere too.
        const closed = branches.every((branch) => branch.at(-1)?.kind === "jump");
        const way = closed
          ? [transition(), jumpFrom(chart, choice.path)]
          : [transition()];
        const next: Part = { ...choice.node, branches: [...branches, way] };
        return {
          chart: replaceIn(chart, choice.path, next),
          selection: [...choice.path, "branches", branches.length, 0],
        };
      }
      if (node.kind !== "transition") return null;
      const after = parts[index + 1];
      const jump = after?.kind === "jump" ? after : null;
      const ways: Part[][] =
        jump === null
          ? [[node], [transition()]]
          : [
              [node, jump],
              [transition(), { ...jump }],
            ];
      return {
        chart: splice(chart, at, index, jump === null ? 1 : 2, {
          kind: "choice",
          branches: ways,
        }),
        selection: [...path, "branches", 1, 0],
      };
    }
  }
}

// True if a change leaves a chart with more faults of some kind than it had. A chart that
// is already out of order may be changed, but not made worse.
function worse(next: Part[], former: ErrorCode[], ignored?: ErrorCode): boolean {
  const left = [...former];
  return chartFaults(next).some((code) => {
    if (code === ignored) return false;
    const found = left.indexOf(code);
    if (found < 0) return true;
    left.splice(found, 1);
    return false;
  });
}

// Null if the tool cannot go there.
export function putTool(
  chart: Part[],
  tool: ChartTool,
  target: Target,
  fresh: () => number,
): ChartEdit | null {
  const edit = changed(chart, tool, target, fresh);
  return edit !== null && !worse(edit.chart, chartFaults(chart)) ? edit : null;
}

// The places found for a chart, which never changes: they are asked at each drawing.
const kOffered = new WeakMap<Part[], Map<ChartTool, Target[]>>();

// The places offered to a tool.
export function targetsOf(chart: Part[], tool: ChartTool): Target[] {
  const known = kOffered.get(chart) ?? new Map<ChartTool, Target[]>();
  kOffered.set(chart, known);
  const found = known.get(tool);
  if (found !== undefined) return found;
  const candidates: Target[] = [];
  const place = tool === "step" || tool === "jump" ? "after" : "on";
  if (chart.length === 0) candidates.push({ path: ["chart"], place: "on" });
  const walk = (parts: Part[], at: ChartPath) => {
    parts.forEach((part, i) => {
      const path = [...at, i];
      candidates.push({ path, place });
      if (part.kind !== "choice" && part.kind !== "parallel") return;
      part.branches.forEach((branch, j) => walk(branch, [...path, "branches", j]));
    });
  };
  walk(chart, ["chart"]);
  // Any numbers do while trying, as long as no step has them.
  const used = stepsOf(chart).map((step) => step.number);
  let spare = 0;
  const fresh = () => {
    while (used.includes(spare)) spare++;
    return spare++;
  };
  const faults = chartFaults(chart);
  const offered = candidates.filter((target) => {
    spare = 0;
    const edit = changed(chart, tool, target, fresh);
    return edit !== null && !worse(edit.chart, faults);
  });
  known.set(tool, offered);
  return offered;
}

// Every step of a chart.
function stepsOf(parts: Part[]): Step[] {
  return parts.flatMap((part) => {
    if (part.kind === "step") return [part];
    return part.kind === "choice" || part.kind === "parallel"
      ? part.branches.flatMap(stepsOf)
      : [];
  });
}

// The parts without the branches that are empty, and without the structures left with less
// than two.
function tidy(parts: Part[]): Part[] {
  return parts.flatMap((part): Part[] => {
    if (part.kind !== "choice" && part.kind !== "parallel") return [part];
    const branches = part.branches.map(tidy).filter((branch) => branch.length > 0);
    return branches.length > 1 ? [{ ...part, branches }] : (branches[0] ?? []);
  });
}

// The chart with one initial step again, if it had one and lost it.
function begun(chart: Part[], before: Part[]): Part[] {
  const initial = (parts: Part[]): boolean =>
    parts.some((part) =>
      part.kind === "step"
        ? part.initial === true
        : (part.kind === "choice" || part.kind === "parallel") && part.branches.some(initial),
    );
  const head = chart[0];
  if (head?.kind !== "step" || initial(chart) || !initial(before)) return chart;
  return [{ ...head, initial: true }, ...chart.slice(1)];
}

const isSimple = (part: Part | undefined) =>
  part?.kind === "step" || part?.kind === "transition" || part?.kind === "jump";

// Null if nothing can be taken away there without breaking the order of the parts.
export function removeFrom(chart: Part[], path: ChartPath): ChartEdit | null {
  const node = nodeIn(chart, path);
  if (node === undefined) return null;
  if (path.at(-2) === "actions") {
    const owner = path.slice(0, -2);
    const step = nodeIn(chart, owner) as Step;
    const actions = step.actions!.filter((_, i) => i !== path.at(-1));
    const next: Step = { ...step, actions };
    if (actions.length === 0) delete next.actions;
    return { chart: replaceIn(chart, owner, next), selection: null };
  }
  const { at, index, parts } = placed(chart, path);
  const tries: Part[][] = [];
  if (node.kind === "choice" || node.kind === "parallel") {
    tries.push(splice(chart, at, index, 1, ...node.branches[0]!));
  }
  // A part goes with its neighbour: after it if it can, else before it.
  if (isSimple(parts[index + 1])) tries.push(splice(chart, at, index, 2));
  if (isSimple(parts[index - 1])) tries.push(splice(chart, at, index - 1, 2));
  tries.push(splice(chart, at, index, 1));
  const faults = chartFaults(chart);
  for (const found of tries) {
    const next = begun(tidy(found), chart);
    // A jump may be left leading to a step that is gone: the list of errors says it.
    if (!worse(next, faults, "unknownStep")) return { chart: next, selection: null };
  }
  return null;
}
