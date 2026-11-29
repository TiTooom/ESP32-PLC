// A function box in a ladder network, to try its code on the engine or to see it refused.
import assert from "node:assert/strict";

import { compile } from "../src/compiler/compile.ts";
import type {
  BoxKind,
  BoxPin,
  CodeBox,
  Element,
  Network,
  Operand,
  Program,
  Project,
  Variable,
  VariableType,
} from "../src/model/project.ts";
import { bit } from "./charts.ts";
import { runOnEngine } from "./engine.ts";
import type { Step as Scan } from "./engine.ts";

export const pin = (
  direction: BoxPin["direction"],
  type: VariableType,
  name: string,
  initial?: BoxPin["initial"],
): BoxPin =>
  initial === undefined ? { name, type, direction } : { name, type, direction, initial };
export const box = (name: string, kind: BoxKind, pins: BoxPin[], code: string): CodeBox => ({
  name,
  kind,
  pins,
  code,
});
export const value = (name: string, type: VariableType, initial?: number): Variable =>
  initial === undefined ? { name, type } : { name, type, initial };

export const call = (type: string, name: string, pins: Record<string, Operand>): Element => ({
  kind: "block",
  type,
  name,
  pins,
});
export const rung = (logic: Element, ...targets: string[]): Network => ({
  logic,
  outputs: (targets.length === 0 ? ["spare"] : targets).map((target) => ({
    kind: "coil",
    target,
  })),
});
export const ladder = (...networks: Network[]): Program => ({
  name: "Main",
  language: "ladder",
  networks,
});
export const wire: Element = { kind: "series", items: [] };

export function project(
  boxes: CodeBox[],
  variables: Variable[],
  ...programs: Program[]
): Project {
  return {
    format: 1,
    name: "Test",
    board: "board",
    variables: [...variables, bit("spare")],
    programs,
    boxes,
  };
}

export function runs(source: Project, scans: Scan[]): void {
  const { binary, errors } = compile(source);
  assert.deepEqual(errors, []);
  assert.equal(runOnEngine(binary!, scans), null);
}

// A function box run once in a ladder network, its outputs written into variables of the
// same names with a "_" before.
export function computes(
  code: string,
  inputs: [VariableType, string, number][],
  outputs: [VariableType, string][],
  expected: Record<string, number>,
  loopLimit?: number,
): void {
  const pins = [
    ...inputs.map(([type, name]) => pin("in", type, name)),
    ...outputs.map(([type, name]) => pin("out", type, name)),
  ];
  const variables = [
    ...inputs.map(([type, name, initial]) =>
      type === "BOOL"
        ? bit(`_${name}`, { initial: initial !== 0 })
        : value(`_${name}`, type, initial),
    ),
    ...outputs.map(([type, name]) => value(`_${name}`, type)),
  ];
  const wired = Object.fromEntries(
    [...inputs, ...outputs].map(([, name]) => [name, `_${name}`]),
  );
  // A boolean input takes the power; it is named so only when it comes after the first.
  const firstBool = inputs.find(([type]) => type === "BOOL")?.[1];
  const firstOut = outputs.find(([type]) => type === "BOOL")?.[1];
  const power: Element =
    firstBool === undefined ? wire : { kind: "contact", operand: `_${firstBool}` };
  if (firstBool !== undefined) delete wired[firstBool];
  const held = box("F", "function", pins, code);
  if (loopLimit !== undefined) held.loopLimit = loopLimit;
  const source = project(
    [held],
    variables,
    ladder({
      logic: { kind: "series", items: [power, call("F", "f", wired)] },
      outputs: [{ kind: "coil", target: firstOut === undefined ? "spare" : `_${firstOut}` }],
    }),
  );
  runs(source, [
    {
      expect: Object.fromEntries(
        Object.entries(expected).map(([name, result]) => [`_${name}`, result]),
      ),
    },
  ]);
}

// A box F with an input n and an output q, called once.
export const one = (code: string, pins: BoxPin[] = []) =>
  project(
    [box("F", "function", [pin("in", "INT", "n"), pin("out", "INT", "q"), ...pins], code)],
    [value("v", "INT")],
    ladder(rung(call("F", "f", { n: 1, q: "v" }))),
  );

export const compiles = (source: Project) => compile(source).errors;

// What is refused, as "code box line:column", or with the place in a program.
export const failures = (source: Project) => {
  const result = compile(source);
  assert.equal(result.binary, null);
  return result.errors.map((e) =>
    e.box === undefined ? `${e.code} ${e.at}` : `${e.code} ${e.box} ${e.line}:${e.column}`,
  );
};
