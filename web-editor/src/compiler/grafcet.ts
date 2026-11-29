// The instructions of GRAFCET charts: one evolution at each scan (docs/project-format.md).
//
// A chart runs in this order: the edges of its conditions, the initial steps on the first
// scan, its timers, every transition on the steps as they are, the steps left, the steps
// entered, the timers again, then the actions.
import { isFault, parseCondition } from "../model/condition.ts";
import type { Expression, Side } from "../model/condition.ts";
import type { Action, CallAction, Comparison, Part, Step } from "../model/project.ts";
import type { ErrorCode } from "../model/project_check.ts";
import type { Assembler } from "./assembler.ts";
import { Area, Op, kLimits } from "./binary.ts";
import type { ProgramImage } from "./binary.ts";
import type { BlockType } from "./catalog.ts";
import { comparedAs, comparisonOp, isFailure, loadAs, pinOf } from "./operands.ts";
import type { Instance, Names, Target } from "./operands.ts";

export type Report = (code: ErrorCode, at: string) => void;

// A transition: the steps it leaves, those it enters, and its condition.
export interface Link {
  from: number[];
  to: number[];
  condition: string;
  at: string;
}

export interface Placed {
  step: Step;
  at: string;
}

// The steps and transitions that a chart stands for. Those of a chart out of order, as the
// editor may hold one, are listed too: only a checked chart gives links that mean something.
export function flatten(chart: Part[]): { steps: Placed[]; links: Link[] } {
  const steps: Placed[] = [];
  const links: Link[] = [];
  const lead = (open: Link[], step: number) => open.forEach((link) => link.to.push(step));
  // from: the steps the next transition leaves. open: the transitions that wait for where
  // they lead. Both are given back as the sequence leaves them.
  const walk = (parts: Part[], at: string, from: number[], open: Link[]) => {
    parts.forEach((part, i) => {
      const place = `${at}[${i}]`;
      switch (part.kind) {
        case "step":
          steps.push({ step: part, at: place });
          lead(open, part.number);
          [from, open] = [[part.number], []];
          break;
        case "transition": {
          const condition = part.condition;
          const link = { from, to: [], condition, at: `${place}.condition` };
          links.push(link);
          open = [link];
          break;
        }
        case "jump":
          lead(open, part.step);
          open = [];
          break;
        case "choice":
          open = part.branches.flatMap(
            (branch, j) => walk(branch, `${place}.branches[${j}]`, from, []).open,
          );
          break;
        case "parallel": {
          const ends = part.branches.flatMap((branch, j) => {
            // Every branch begins with a step: the transition before enters them all.
            const head = branch[0];
            if (head?.kind === "step") lead(open, head.number);
            return walk(branch, `${place}.branches[${j}]`, [], []).from;
          });
          [from, open] = [ends, []];
        }
      }
    });
    return { from, open };
  };
  walk(chart, "chart", [], []);
  return { steps, links };
}

interface Edge {
  name: string;
  at: string; // of its first use
  former: number; // the cell that keeps the value of the former scan
  rise?: number; // the cells that tell the edge during this scan
  fall?: number;
}

interface Timer {
  step: number;
  ms: number;
  block: number; // the TON instance
}

// The pins of the timer block that the compiler uses.
interface Pins {
  in: number;
  preset: number;
  done: number;
}

export interface ChartContext {
  out: Assembler;
  names: Names;
  image: ProgramImage;
  catalog: BlockType[];
  steps: ReadonlyMap<number, number>; // the data cell of each step
  // True if an address that the board lacks was reached since the former call.
  lacking(): boolean;
  run(instance: Instance): void; // writes the code of an instance of a code box
}

export class ChartCode {
  private readonly context: ChartContext;
  private readonly pins: Pins | null = null;
  private readonly timer: BlockType | undefined;
  // Of the chart being written. A timer belongs to one chart: another one that reads the
  // same time would start it earlier.
  private timers = new Map<string, Timer>();
  private edges = new Map<string, Edge>();
  private report: Report = () => {};

  constructor(context: ChartContext) {
    this.context = context;
    this.timer = context.catalog.find((block) => block.type === "TON");
    if (this.timer === undefined) return;
    const [input, preset, done] = ["IN", "PT", "Q"].map((pin) => pinOf(this.timer!, pin));
    if (input! >= 0 && preset! >= 0 && done! >= 0) {
      this.pins = { in: input!, preset: preset!, done: done! };
    }
  }

  chart(parts: Part[], report: Report): void {
    // An operand is read more than once: one error for a place is enough.
    const said = new Set<string>();
    this.report = (code, at) => {
      if (said.has(`${code} ${at}`)) return;
      said.add(`${code} ${at}`);
      report(code, at);
    };
    this.edges = new Map();
    this.timers = new Map();
    const { out, steps: cells } = this.context;
    const { steps, links } = flatten(parts);
    if (steps.length === 0) return;

    const transitions = links.map((link) => ({ ...link, tree: tree(link.condition) }));
    const actions = steps.flatMap(({ step, at }) =>
      (step.actions ?? []).map((action, i) => ({
        action,
        step: step.number,
        at: `${at}.actions[${i}]`,
        tree:
          action.kind === "continuous" && action.when !== undefined
            ? tree(action.when)
            : null,
      })),
    );
    const used = new Set<Timer>();
    for (const found of transitions) this.collect(found.tree, found.at, used);
    for (const found of actions) {
      if (found.tree !== null) this.collect(found.tree, `${found.at}.when`, used);
    }

    const started = this.cell();
    const cell = (step: number) => cells.get(step)!;

    this.writeEdges();
    for (const { step } of steps) {
      if (step.initial !== true) continue;
      this.load(cell(step.number));
      this.load(started);
      out.emit(Op.not, 0);
      out.emit(Op.or, -1);
      this.store(cell(step.number));
    }
    this.writeTimers(used);

    // Every transition is judged before any step changes.
    const cleared = transitions.map(({ from, tree, at }) => {
      this.load(started);
      for (const step of from) {
        this.load(cell(step));
        out.emit(Op.and, -1);
      }
      this.condition(tree, at);
      out.emit(Op.and, -1);
      const kept = this.cell();
      this.store(kept);
      return kept;
    });
    out.push(1);
    this.store(started);
    // The steps left first: a step left and entered in the same scan stays active.
    transitions.forEach(({ from }, i) => {
      for (const step of from) {
        this.load(cell(step));
        this.load(cleared[i]!);
        out.emit(Op.not, 0);
        out.emit(Op.and, -1);
        this.store(cell(step));
      }
    });
    transitions.forEach(({ to }, i) => {
      for (const step of to) {
        this.load(cell(step));
        this.load(cleared[i]!);
        out.emit(Op.or, -1);
        this.store(cell(step));
      }
    });
    this.writeTimers(used);

    this.writeStored(actions);
    this.writeContinuous(actions);
    // The boxes that run while their step is active, after what the chart holds.
    for (const { action, step, at } of actions) {
      if (action.kind !== "call" || action.on !== undefined) continue;
      this.load(cells.get(step)!);
      this.call(action, at);
    }
  }

  private cell(): number {
    return this.context.image.data.push(0) - 1;
  }

  private load(cell: number): void {
    this.context.out.emit(Op.load, 1, Area.d, cell);
  }

  private store(cell: number): void {
    this.context.out.emit(Op.store, -1, Area.d, cell);
  }

  // Notes the edges and the timers that a condition needs.
  private collect(node: Expression, at: string, used: Set<Timer>): void {
    switch (node.kind) {
      case "not":
        this.collect(node.of, at, used);
        break;
      case "and":
      case "or":
      case "xor":
        for (const item of node.items) this.collect(item, at, used);
        break;
      case "rise":
      case "fall": {
        const key = node.name.toLowerCase();
        const edge = this.edges.get(key) ?? { name: node.name, at, former: this.cell() };
        edge[node.kind] ??= this.cell();
        this.edges.set(key, edge);
        break;
      }
      case "delay": {
        const found = this.timerOf(node.step, node.ms);
        if (found === null) this.report("unknownBlock", at);
        else used.add(found);
        break;
      }
      default:
        break;
    }
  }

  private timerOf(step: number, ms: number): Timer | null {
    const key = `${step}/${ms}`;
    let found = this.timers.get(key);
    if (found === undefined) {
      if (this.pins === null) return null;
      const { key: typeKey, version } = this.timer!;
      const block = this.context.image.blocks.push({ typeKey, version }) - 1;
      found = { step, ms, block };
      this.timers.set(key, found);
    }
    return found;
  }

  private writeEdges(): void {
    const { out } = this.context;
    for (const edge of this.edges.values()) {
      const value = () => this.boolean(edge.name, edge.at);
      if (edge.rise !== undefined) {
        value();
        this.load(edge.former);
        out.emit(Op.not, 0);
        out.emit(Op.and, -1);
        this.store(edge.rise);
      }
      if (edge.fall !== undefined) {
        value();
        out.emit(Op.not, 0);
        this.load(edge.former);
        out.emit(Op.and, -1);
        this.store(edge.fall);
      }
      value();
      this.store(edge.former);
    }
  }

  // A timer follows its step: called before the transitions, which read it, and after
  // them, so that it starts with the activation and stops with the deactivation.
  private writeTimers(used: Set<Timer>): void {
    const { out, steps } = this.context;
    const pins = this.pins!;
    for (const { step, ms, block } of used) {
      this.load(steps.get(step)!);
      out.emit(Op.setPin, -1, pins.in, block);
      out.push(ms);
      out.emit(Op.setPin, -1, pins.preset, block);
      out.emit(Op.call, 0, 0, block);
    }
  }

  private writeStored(actions: { action: Action; step: number; at: string }[]): void {
    const { out, steps } = this.context;
    const stored = actions.filter(
      ({ action }) =>
        action.kind === "set" || action.kind === "reset" || calledOnce(action),
    );
    // The activity of the former scan tells an activation and a deactivation.
    const former = new Map<number, number>();
    for (const { step } of stored) {
      if (!former.has(step)) former.set(step, this.cell());
    }
    // Deactivations first: an activation of the same scan wins.
    for (const wanted of ["deactivation", "activation"]) {
      for (const { action, step, at } of stored) {
        if (action.kind === "continuous" || action.on !== wanted) continue;
        const [on, off] =
          wanted === "activation"
            ? [steps.get(step)!, former.get(step)!]
            : [former.get(step)!, steps.get(step)!];
        // True during the scan where the step becomes active, or inactive.
        const edge = () => {
          this.load(on);
          this.load(off);
          out.emit(Op.not, 0);
          out.emit(Op.and, -1);
        };
        if (action.kind === "call") {
          edge();
          this.call(action, at);
          continue;
        }
        const target = this.target(action.target, `${at}.target`);
        if (target === null) continue;
        out.emit(Op.load, 1, target.area, target.index);
        edge();
        if (action.kind === "reset") out.emit(Op.not, 0);
        out.emit(action.kind === "set" ? Op.or : Op.and, -1);
        out.emit(Op.store, -1, target.area, target.index);
      }
    }
    for (const [step, cell] of former) {
      this.load(steps.get(step)!);
      this.store(cell);
    }
  }

  // The target of continuous actions is true while one of their steps is active and its
  // condition holds, and false otherwise.
  private writeContinuous(
    actions: { action: Action; step: number; at: string; tree: Expression | null }[],
  ): void {
    const { out, steps } = this.context;
    const targets = new Map<string, typeof actions>();
    for (const found of actions) {
      if (found.action.kind !== "continuous") continue;
      const key = found.action.target.toLowerCase();
      targets.set(key, [...(targets.get(key) ?? []), found]);
    }
    for (const held of targets.values()) {
      const { action, at } = held[0]!;
      const name = (action as { target: string }).target;
      const target = this.target(name, `${at}.target`);
      out.push(0);
      for (const { step, tree, at: place } of held) {
        this.load(steps.get(step)!);
        if (tree !== null) {
          this.condition(tree, `${place}.when`);
          out.emit(Op.and, -1);
        }
        out.emit(Op.or, -1);
      }
      if (target === null) out.emit(Op.drop, -1);
      else out.emit(Op.store, -1, target.area, target.index);
    }
  }

  // Takes the stack: runs the box of an action if it is true.
  private call(action: CallAction, at: string): void {
    const { out, names } = this.context;
    const skip = out.jump(Op.jz, -1);
    const instance = names.instance(action.name);
    if (instance?.cells !== undefined) {
      const { block, cells } = instance;
      const given = new Map<number, string>(); // pin to the key that names it
      for (const key of Object.keys(action.pins)) {
        const pin = pinOf(block, key);
        if (pin < 0) this.report("unknownPin", `${at}.pins.${key}`);
        else if (given.has(pin)) this.report("duplicateName", `${at}.pins.${key}`);
        else given.set(pin, key);
      }
      block.pins.forEach((pin, number) => {
        if (pin.direction !== "in") return;
        const key = given.get(number);
        if (key === undefined) {
          if (pin.type !== "BOOL") return this.report("missingPin", `${at}.pins`);
          out.push(0);
        } else {
          const value = names.value(action.pins[key]!);
          const load = isFailure(value) ? null : loadAs(value, pin.type);
          if (this.context.lacking()) this.report("noSuchPoint", `${at}.pins.${key}`);
          if (load === null) {
            const code = isFailure(value) ? value : "typeMismatch";
            return this.report(code, `${at}.pins.${key}`);
          }
          out.add(load);
        }
        this.store(cells[number]!);
      });
      this.context.run(instance);
      block.pins.forEach((pin, number) => {
        const key = given.get(number);
        if (pin.direction !== "out" || key === undefined) return;
        const place = `${at}.pins.${key}`;
        const target = names.target(action.pins[key]!);
        if (this.context.lacking()) this.report("noSuchPoint", place);
        const fits =
          !isFailure(target) &&
          (target.type === pin.type || (pin.type === "INT" && target.type === "DINT"));
        if (isFailure(target) || !fits) {
          return this.report(isFailure(target) ? target : "typeMismatch", place);
        }
        this.load(cells[number]!);
        out.emit(Op.store, -1, target.area, target.index);
      });
    }
    out.land(skip);
  }

  private target(name: string, at: string): Target | null {
    const target = this.context.names.target(name);
    if (this.context.lacking()) this.report("noSuchPoint", at);
    if (isFailure(target) || target.type !== "BOOL") {
      this.report(isFailure(target) ? target : "notBoolean", at);
      return null;
    }
    return target;
  }

  // Pushes the value of a condition. Only a condition nests deep in the stack.
  private condition(node: Expression, at: string): void {
    const { out } = this.context;
    out.measure();
    this.expression(node, at);
    if (out.measure() > kLimits.stackDepth) this.report("tooComplex", at);
    if (this.context.lacking()) this.report("noSuchPoint", at);
  }

  private boolean(name: string, at: string): void {
    const value = this.context.names.value(name);
    if (this.context.lacking()) this.report("noSuchPoint", at);
    if (isFailure(value) || value.kind !== "BOOL") {
      this.report(isFailure(value) ? value : "notBoolean", at);
      this.context.out.push(0);
      return;
    }
    this.context.out.add(value.load);
  }

  private expression(node: Expression, at: string): void {
    const { out } = this.context;
    switch (node.kind) {
      case "constant":
        out.push(Number(node.value));
        break;
      case "operand":
        this.boolean(node.name, at);
        break;
      case "not":
        this.expression(node.of, at);
        out.emit(Op.not, 0);
        break;
      case "and":
      case "or":
      case "xor":
        node.items.forEach((item, i) => {
          this.expression(item, at);
          if (i > 0) out.emit(Op[node.kind], -1);
        });
        break;
      case "rise":
      case "fall":
        this.load(this.edges.get(node.name.toLowerCase())![node.kind]!);
        break;
      case "delay": {
        const found = this.timers.get(`${node.step}/${node.ms}`);
        if (found === undefined) out.push(0); // already reported
        else out.emit(Op.getPin, 1, this.pins!.done, found.block);
        break;
      }
      case "compare":
        this.compare(node.op, node.left, node.right, at);
    }
  }

  private compare(op: Comparison, first: Side, second: Side, at: string): void {
    const { out, names } = this.context;
    const left = names.value(first.operand);
    const right = names.value(second.operand);
    if (isFailure(left) || isFailure(right)) {
      this.report(isFailure(left) ? left : (right as ErrorCode), at);
      out.push(0);
      return;
    }
    const type = comparedAs(left, right);
    const ordered = op !== "=" && op !== "<>";
    // A constant written as a time is compared with a time only.
    const untimed = (first.duration === true || second.duration === true) && type !== "TIME";
    if (type === null || untimed || (type === "BOOL" && ordered)) {
      this.report("typeMismatch", at);
      out.push(0);
      return;
    }
    out.add(loadAs(left, type)!);
    out.add(loadAs(right, type)!);
    out.emit(comparisonOp(op, type), -1);
  }
}

// A box that runs once, when its step becomes active or inactive.
const calledOnce = (action: Action) => action.kind === "call" && action.on !== undefined;

// The tree of a condition that the check of the project has read.
function tree(condition: string): Expression {
  const found = parseCondition(condition);
  if (isFault(found)) throw new Error(`unchecked condition: ${condition}`);
  return found;
}
