// The live view of a chart: what is asked of the board, and what its answers light.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { compile } from "../src/compiler/compile.ts";
import { chartState, holds } from "../src/grafcet/watch.ts";
import { parseCondition } from "../src/model/condition.ts";
import type { Expression } from "../src/model/condition.ts";
import type { Operand, Part } from "../src/model/project.ts";
import { powered, reading, watched } from "../src/ladder/watch.ts";
import type { Reading } from "../src/ladder/watch.ts";
import {
  bit,
  choice,
  during,
  first,
  grafcet,
  input,
  jump,
  onEntry,
  onExit,
  output,
  projectOf,
  step,
  together,
  when,
} from "./charts.ts";
import { compilerFound, runOnEngine } from "./engine.ts";

const values =
  (known: Record<string, number | boolean>): Reading =>
  (operand: Operand) =>
    typeof operand === "string" ? known[operand] : operand;

const project = () =>
  projectOf(
    [
      input("a", 0),
      input("b", 1),
      output("motor", 0),
      bit("memory"),
      bit("stored"),
      { name: "count", type: "DINT", initial: 3 },
    ],
    grafcet(
      "Cycle",
      first(0, during("memory", "count > 2")),
      when("a AND RE(b)"),
      step(1, during("motor"), onEntry("set", "stored")),
      when("2s/X1 OR %I1"),
      jump(0),
    ),
  );

test("asks for the steps first, then what is read and written", () => {
  const source = project();
  const { places, errors } = compile(source);
  assert.deepEqual(errors, []);
  const list = watched(source.programs[0]!, places);
  assert.deepEqual(list.operands.slice(0, 2), ["x0", "x1"]);
  assert.deepEqual(
    [...list.operands].sort(),
    ["%i1", "a", "b", "count", "memory", "motor", "stored", "x0", "x1"],
  );
  assert.match(list.addresses[0]!, /^D[0-9]+$/);
  assert.equal(list.truncated, false);
});

test("a large chart keeps its steps within what the board watches", () => {
  const chart: Part[] = [first(0)];
  for (let i = 1; i < 70; i++) chart.push(when("a"), step(i));
  const source = projectOf([bit("a")], grafcet("Long", ...chart));
  const list = watched(source.programs[0]!, compile(source).places);
  assert.equal(list.operands.length, 64);
  assert.deepEqual(list.operands.slice(0, 3), ["x0", "x1", "x2"]);
  assert.equal(list.truncated, true);
});

test("a step is read as a boolean", () => {
  const read = reading([], ["x0", "x1"], [1, 0]);
  assert.equal(read("X0"), true);
  assert.equal(read("x1"), false);
});

describe("what is known of a condition", () => {
  const known = values({ t: true, f: false, n: 4, X1: true, X2: false });
  const of = (text: string) => holds(parseCondition(text) as Expression, known);

  test("follows the logic as far as the values go", () => {
    assert.equal(of("t AND NOT f"), true);
    assert.equal(of("t XOR t"), false);
    assert.equal(of("n > 3 AND n <> 5"), true);
    assert.equal(of("n < 3 OR f"), false);
    assert.equal(of("1"), true);
  });

  test("stays unknown where a value or a time is missing", () => {
    assert.equal(of("RE(t)"), undefined);
    assert.equal(of("unseen"), undefined);
    assert.equal(of("2s/X1"), undefined);
    assert.equal(of("unseen > 2"), undefined);
    assert.equal(of("t XOR unseen"), undefined);
    // One side may settle it.
    assert.equal(of("f AND RE(t)"), false);
    assert.equal(of("t OR RE(t)"), true);
    assert.equal(of("t AND RE(t)"), undefined);
    // The time of a step that is not active has not run out.
    assert.equal(of("2s/X2"), false);
  });
});

test("lights the active steps, the transitions and the actions that act", () => {
  const chart: Part[] = [
    first(0, during("m"), onEntry("set", "q"), onExit("reset", "q")),
    choice([when("a"), step(1)], [when("b"), step(2)]),
    step(3),
    when("a"),
    together([step(4, during("m"))], [step(5, onEntry("reset", "r"))]),
    when("b"),
    jump(0),
  ];
  const state = chartState(
    chart,
    values({ X0: false, X3: true, X4: false, X5: true, a: false, b: true, m: true, r: false }),
  );
  const lit = [...state].filter(([, shown]) => shown.lit).map(([path]) => path);
  const enabled = [...state].filter(([, shown]) => shown.enabled).map(([path]) => path);
  assert.deepEqual(lit.sort(), [
    "chart[1].branches[1][0]",
    "chart[2]",
    "chart[4].branches[1][0]",
    "chart[4].branches[1][0].actions[0]",
    "chart[5]",
  ]);
  // Only the transition that follows the active step; the end of the parallel waits for
  // both of its steps.
  assert.deepEqual(enabled, ["chart[3]"]);
});

test("an action is lit only while it acts", () => {
  const chart: Part[] = [
    first(
      0,
      during("m", "go"),
      during("m", "2s/X0"),
      onExit("set", "m"),
      onEntry("set", "m"),
      onEntry("reset", "m"),
    ),
  ];
  const state = chartState(chart, values({ X0: true, go: false, m: true }));
  const lit = [0, 1, 2, 3, 4].map((i) => state.get(`chart[0].actions[${i}]`)!.lit);
  // A false condition, a time not given, an exit not made yet, a target true, one false.
  assert.deepEqual(lit, [false, true, false, true, false]);
});

test("a step whose value the board does not give is not shown as inactive", () => {
  const chart: Part[] = [first(0), when("a"), step(1)];
  const state = chartState(chart, values({ X0: false, a: true }));
  assert.equal(state.get("chart[0]")!.unknown, false);
  assert.equal(state.get("chart[2]")!.unknown, true);
});

test("REAL values are compared as the engine compares them", { skip: !compilerFound }, () => {
  const comparisons = ["=", "<>", "<", "<=", ">", ">="] as const;
  const limits = [0.1, 0.2, 16777217.5, -0.3, 2.5];
  for (const limit of limits) {
    const source = projectOf(
      [
        { name: "level", type: "REAL", initial: limit },
        ...comparisons.map((_, i) => bit(`r${i}`)),
      ],
      grafcet("A", first(0, ...comparisons.map((op, i) => during(`r${i}`, `level ${op} ${limit}`)))),
    );
    const { binary } = compile(source);
    // What the board gives for the variable: its bits as a float of 32 bits.
    const bits = new Int32Array(new Float32Array([limit]).buffer)[0]!;
    const read = reading(source.variables, ["level"], [bits]);
    const shown = comparisons.map((op) =>
      holds(parseCondition(`level ${op} ${limit}`) as Expression, read),
    );
    const contacts = comparisons.map((op) =>
      powered({ kind: "compare", op, left: "level", right: limit }, read),
    );
    assert.deepEqual(contacts, shown);
    const expect = Object.fromEntries(shown.map((value, i) => [`r${i}`, value ? 1 : 0]));
    assert.equal(runOnEngine(binary!, [{ expect }]), null, String(limit));
  }
});

test("what the board gives lights what the engine does", { skip: !compilerFound }, () => {
  const source = project();
  const { binary, places } = compile(source);
  const list = watched(source.programs[0]!, places);
  const names = list.addresses.map((address) => `%${address}`);
  // The values the engine holds after the step that a rising edge starts.
  const expected = [0, 1].map((n) => `%D${places.get(`X${n}`)!.index}`);
  assert.deepEqual(names.slice(0, 2), expected);
  assert.equal(
    runOnEngine(binary!, [
      { expect: { [expected[0]!]: 1, [expected[1]!]: 0 } },
      { set: { "%I0": 1, "%I1": 1 }, expect: { [expected[0]!]: 0, [expected[1]!]: 1 } },
    ]),
    null,
  );
});
