// Short forms to write GRAFCET projects in the tests.
import type {
  Action,
  Part,
  Program,
  Project,
  Step,
  Variable,
} from "../src/model/project.ts";

export const bit = (name: string, extra: Partial<Variable> = {}): Variable => ({
  name,
  type: "BOOL",
  ...extra,
});
export const input = (name: string, index: number) => bit(name, { address: `%I${index}` });
export const output = (name: string, index: number) => bit(name, { address: `%Q${index}` });

export const step = (number: number, ...actions: Action[]): Step =>
  actions.length === 0 ? { kind: "step", number } : { kind: "step", number, actions };
export const first = (number: number, ...actions: Action[]): Step => ({
  ...step(number, ...actions),
  initial: true,
});
export const when = (condition: string): Part => ({ kind: "transition", condition });
export const choice = (...branches: Part[][]): Part => ({ kind: "choice", branches });
export const together = (...branches: Part[][]): Part => ({ kind: "parallel", branches });
export const jump = (target: number): Part => ({ kind: "jump", step: target });

export const during = (target: string, condition?: string): Action =>
  condition === undefined
    ? { kind: "continuous", target }
    : { kind: "continuous", target, when: condition };
export const onEntry = (kind: "set" | "reset", target: string): Action => ({
  kind,
  target,
  on: "activation",
});
export const onExit = (kind: "set" | "reset", target: string): Action => ({
  kind,
  target,
  on: "deactivation",
});

export const grafcet = (name: string, ...chart: Part[]): Program => ({
  name,
  language: "grafcet",
  chart,
});

export const projectOf = (variables: Variable[], ...programs: Program[]): Project => ({
  format: 1,
  name: "Test",
  board: "board",
  variables,
  programs,
});
