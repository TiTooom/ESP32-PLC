// The changes of the editor on a network. Each gives a new network and leaves the former
// one as it was, so that it can be taken back. A network stays tidy: no series within a
// series, no parallel within a parallel, no group of one.
import type { Coil, Element, Network, Operand, Parallel, Series } from "../model/project.ts";

// The way to a place of a network, such as ["logic", "items", 0].
export type Path = readonly (string | number)[];

export interface Selection {
  path: Path;
  to?: number; // index of the last item selected, in the series of the first one
}

export type Node = Element | Coil;

export interface Edit {
  network: Network;
  selection: Selection | null; // what to select after the change
}

// Where an added element goes, seen from the selected place.
export type Side = "before" | "after" | "parallel";

// As the errors of the compiler name a place: "logic.items[0]".
export function pathText(path: Path): string {
  return path.reduce<string>(
    (text, step) =>
      typeof step === "number" ? `${text}[${step}]` : text === "" ? step : `${text}.${step}`,
    "",
  );
}

// True if `path` is `place` or lies in it, as the compiler writes them.
export const within = (path: string, place: string) =>
  path === place || path.startsWith(`${place}.`) || path.startsWith(`${place}[`);

// The box that holds a place, among those of a drawing; the innermost one, or "".
export function innermost(boxes: string[], at: string): string {
  return boxes
    .filter((box) => within(at, box))
    .reduce((best, box) => (box.length > best.length ? box : best), "");
}

export const isOutput = (path: Path) => path.length === 2 && path[0] === "outputs";

const isWire = (element: Element) => element.kind === "series" && element.items.length === 0;
const series = (items: Element[]): Series => ({ kind: "series", items });
const parallel = (branches: Element[]): Parallel => ({ kind: "parallel", branches });

export function nodeAt(network: Network, path: Path): Node | undefined {
  let value: unknown = network;
  for (const step of path) {
    if (typeof value !== "object" || value === null || !Object.hasOwn(value, step)) {
      return undefined;
    }
    value = (value as Record<string | number, unknown>)[step];
  }
  return typeof value === "object" && value !== null && "kind" in value
    ? (value as Node)
    : undefined;
}

// The place of this very object, or null.
export function pathOf(network: Network, node: Node): Path | null {
  const within = (element: Element, path: Path): Path | null => {
    if (element === node) return path;
    const [key, children] =
      element.kind === "series"
        ? ["items", element.items]
        : element.kind === "parallel"
          ? ["branches", element.branches]
          : ["", []];
    for (const [i, child] of children.entries()) {
      const found = within(child, [...path, key, i]);
      if (found !== null) return found;
    }
    return null;
  };
  const logic = within(network.logic, ["logic"]);
  if (logic !== null) return logic;
  for (const [i, output] of network.outputs.entries()) {
    if (output === node) return ["outputs", i];
    if (output.when === undefined) continue;
    const found = within(output.when, ["outputs", i, "when"]);
    if (found !== null) return found;
  }
  return null;
}

// A copy of a value with one place of it replaced.
function set<T>(value: T, path: Path, next: unknown): T {
  const [step, ...rest] = path;
  if (step === undefined) return next as T;
  const copy = (Array.isArray(value) ? [...value] : { ...value }) as Record<
    string | number,
    unknown
  >;
  copy[step] = set(copy[step], rest, next);
  return copy as T;
}

// The element without needless groups; itself if it had none.
function flat(element: Element): Element {
  if (element.kind !== "series" && element.kind !== "parallel") return element;
  const children = element.kind === "series" ? element.items : element.branches;
  const next = children.flatMap((child) => {
    const tidied = flat(child);
    if (tidied.kind !== element.kind) return [tidied];
    return tidied.kind === "series" ? tidied.items : (tidied as Parallel).branches;
  });
  if (next.length === 1) return next[0]!;
  if (next.length === children.length && next.every((child, i) => child === children[i])) {
    return element;
  }
  return element.kind === "series" ? series(next) : parallel(next);
}

// A condition that is only a wire is no condition.
function tidyOutput(output: Coil): Coil {
  if (output.when === undefined) return output;
  const when = flat(output.when);
  if (isWire(when)) {
    const { when: _wire, ...bare } = output;
    return bare;
  }
  return when === output.when ? output : { ...output, when };
}

function done(network: Network, focus: Node | undefined): Edit {
  const tidied = {
    ...network,
    logic: flat(network.logic),
    outputs: network.outputs.map(tidyOutput),
  };
  const path = focus === undefined ? null : pathOf(tidied, focus);
  return { network: tidied, selection: path === null ? null : { path } };
}

const nothing = (network: Network): Edit => ({ network, selection: null });

// The series that a selection of several items belongs to.
function rangeOf(network: Network, { path, to }: Selection) {
  const from = path[path.length - 1];
  if (to === undefined || typeof from !== "number") return null;
  const place = path.slice(0, -2);
  const group = nodeAt(network, place);
  return group?.kind === "series" ? { place, group, from, to } : null;
}

export function insert(
  network: Network,
  selection: Selection,
  element: Element,
  side: Side,
): Edit {
  const node = nodeAt(network, selection.path);
  if (node === undefined) return nothing(network);
  const join = (target: Element): Element =>
    side === "parallel"
      ? parallel([target, element])
      : series(side === "before" ? [element, target] : [target, element]);

  // On a coil, a condition of this output alone.
  if (isOutput(selection.path)) {
    const coil = node as Coil;
    // Beside no condition at all, an element would decide nothing.
    if (coil.when === undefined && side === "parallel") return nothing(network);
    const when = coil.when === undefined ? element : join(coil.when);
    return done(set(network, selection.path, { ...coil, when }), element);
  }
  const range = rangeOf(network, selection);
  if (range !== null) {
    const { items } = range.group;
    const replaced = [
      ...items.slice(0, range.from),
      join(series(items.slice(range.from, range.to + 1))),
      ...items.slice(range.to + 1),
    ];
    return done(set(network, range.place, series(replaced)), element);
  }
  const target = node as Element;
  // An element put on a wire takes its place: beside a wire, it would decide nothing.
  const next = isWire(target) ? element : join(target);
  return done(set(network, selection.path, next), element);
}

export function remove(network: Network, selection: Selection): Edit {
  const { path } = selection;
  const node = nodeAt(network, path);
  if (node === undefined) return nothing(network);
  if (isOutput(path)) {
    const index = path[1] as number;
    // A network keeps one output at least.
    const outputs: Coil[] =
      network.outputs.length > 1
        ? network.outputs.filter((_, i) => i !== index)
        : [{ kind: "coil", target: "" }];
    return done({ ...network, outputs }, outputs[Math.min(index, outputs.length - 1)]);
  }
  if (path.length === 1) {
    const wire = series([]);
    return done({ ...network, logic: wire }, wire);
  }
  if (path[path.length - 1] === "when") {
    const place = path.slice(0, -1);
    const { when: _removed, ...bare } = nodeAt(network, place) as Coil;
    return done(set(network, place, bare), bare);
  }
  const index = path[path.length - 1] as number;
  const place = path.slice(0, -2);
  const group = nodeAt(network, place) as Series | Parallel;
  const children = [...(group.kind === "series" ? group.items : group.branches)];
  children.splice(index, (selection.to ?? index) - index + 1);
  // A branch emptied of its items goes: left as a wire, it would always pass the power.
  if (children.length === 0 && place[place.length - 2] === "branches") {
    return remove(network, { path: place });
  }
  const next = group.kind === "series" ? series(children) : parallel(children);
  const focus = children[Math.min(index, children.length - 1)] ?? next;
  return done(set(network, place, next), focus);
}

// A new output after the selected one, or the last.
export function addOutput(
  network: Network,
  selection: Selection | null,
  coil: Coil = { kind: "coil", target: "" },
): Edit {
  const path = selection?.path;
  const index =
    path?.[0] === "outputs" ? (path[1] as number) + 1 : network.outputs.length;
  const outputs = [...network.outputs];
  outputs.splice(index, 0, coil);
  return done({ ...network, outputs }, coil);
}

export function replace(network: Network, path: Path, node: Node): Edit {
  if (nodeAt(network, path) === undefined) return nothing(network);
  return done(set(network, path, node), node);
}

// Selects from the selected item to this one if both belong to a series, else this one.
export function extend(network: Network, selection: Selection | null, path: Path): Selection {
  const alone = { path };
  const index = path[path.length - 1];
  if (selection === null || path[path.length - 2] !== "items" || typeof index !== "number") {
    return alone;
  }
  const first = selection.path[selection.path.length - 1];
  const sameSeries =
    selection.path.length === path.length &&
    pathText(selection.path.slice(0, -1)) === pathText(path.slice(0, -1)) &&
    nodeAt(network, selection.path) !== undefined;
  if (!sameSeries || typeof first !== "number") return alone;
  const from = Math.min(first, index);
  const to = Math.max(selection.to ?? first, index);
  return from === to ? alone : { path: [...path.slice(0, -1), from], to };
}

// What is typed in the field of an operand: nothing, a constant, or a name.
export function parseOperand(typed: string): Operand | undefined {
  const text = typed.trim();
  if (text === "") return undefined;
  if (/^(true|false)$/i.test(text)) return text.toLowerCase() === "true";
  const decimal = text.replace(/^(-?\d+),(\d+)$/, "$1.$2");
  if (/^-?\d+(\.\d+)?([eE][-+]?\d+)?$/.test(decimal) && Number.isFinite(Number(decimal))) {
    return Number(decimal);
  }
  return text;
}
