// Comparisons, blocks and their pins: compiled, typed, and run by the engine.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { compile } from "../src/compiler/compile.ts";
import { kStandardBlocks } from "../src/compiler/catalog.ts";
import { kLimits } from "../src/compiler/binary.ts";
import type { Coil, Element, Network, Operand, Project, Variable } from "../src/model/project.ts";
import { compilerFound, engineCatalog, runOnEngine } from "./engine.ts";
import type { Step } from "./engine.ts";
import { selfHold } from "./examples.ts";

const variable = (
  name: string,
  type: Variable["type"] = "BOOL",
  extra: Partial<Variable> = {},
): Variable => ({ name, type, ...extra });
const input = (name: string, index: number) =>
  variable(name, "BOOL", { address: `%I${index}` });

const contact = (operand: string, negated = false): Element =>
  negated ? { kind: "contact", operand, negated } : { kind: "contact", operand };
const series = (...items: Element[]): Element => ({ kind: "series", items });
const parallel = (...branches: Element[]): Element => ({ kind: "parallel", branches });
const compare = (left: Operand, op: string, right: Operand): Element =>
  ({ kind: "compare", op, left, right }) as Element;
const block = (type: string, name: string, pins: Record<string, Operand> = {}): Element => ({
  kind: "block",
  type,
  name,
  pins,
});
const coil = (target: string, extra: Partial<Coil> = {}): Coil => ({
  kind: "coil",
  target,
  ...extra,
});
const rung = (logic: Element, ...outputs: Coil[]): Network => ({ logic, outputs });

function project(variables: Variable[], ...networks: Network[]): Project {
  return {
    format: 1,
    name: "Test",
    board: "board",
    variables,
    programs: [{ name: "Main", language: "ladder", networks }],
  };
}

function runs(source: unknown, steps: Step[]): void {
  const result = compile(source);
  assert.deepEqual(result.errors, []);
  assert.equal(runOnEngine(result.binary!, steps), null);
}

// "code at path" of each error.
function errors(source: unknown, options = {}): string[] {
  const result = compile(source, options);
  assert.equal(result.binary === null, result.errors.length > 0);
  return result.errors.map((error) => `${error.code} ${error.at}`);
}

const kVariables = [
  variable("a"),
  variable("b"),
  variable("q"),
  variable("i", "INT"),
  variable("n", "DINT"),
  variable("r", "REAL"),
  variable("t", "TIME"),
];
const one = (logic: Element, ...outputs: Coil[]) =>
  errors(project(kVariables, rung(logic, ...(outputs.length > 0 ? outputs : [coil("q")]))));

test("comparisons ask for values of the same kind", () => {
  for (const [left, right] of [
    ["i", "n"], ["i", 5], ["n", -2147483648], ["r", 1.5], ["r", 2], ["t", 500],
    ["t", "t"], [1, 2], [1.5, 2], ["a", "b"], ["a", true],
  ] as [Operand, Operand][]) {
    assert.deepEqual(one(compare(left, "=", right)), [], `${left} = ${right}`);
  }
  for (const [left, right] of [
    ["i", "r"], ["n", 1.5], ["t", "n"], ["t", -1], ["a", 1], ["i", true],
    ["r", "t"], [true, 1],
  ] as [Operand, Operand][]) {
    assert.deepEqual(one(compare(left, "=", right)), ["typeMismatch logic"], `${left} = ${right}`);
  }
  assert.deepEqual(one(compare("a", "<", "b")), ["typeMismatch logic"]);
  // A whole number too large for any type is faulted where it stands.
  assert.deepEqual(one(compare("n", "=", 2147483648)), ["typeMismatch logic"]);
  assert.deepEqual(one(compare("r", "<", 3000000000)), []);
});

test("pins are checked against the block", () => {
  assert.deepEqual(one(block("NONE", "x")), ["unknownBlock logic.type"]);
  assert.deepEqual(one(block("ton", "x", { PT: 1 })), ["unknownBlock logic.type"]);
  assert.deepEqual(one(block("TON", "x")), ["missingPin logic.pins"]);
  assert.deepEqual(one(block("TON", "x", { PT: 1, XX: 1 })), ["unknownPin logic.pins.XX"]);
  assert.deepEqual(one(block("TON", "x", { PT: 1, IN: "a" })), ["powerPin logic.pins.IN"]);
  assert.deepEqual(one(block("TON", "x", { PT: 1, pt: 2 })), ["duplicateName logic.pins.pt"]);
  assert.deepEqual(one(block("TON", "x", { pt: "t", q: "a", et: "t" })), []);
  for (const pt of ["n", -1, 1.5, true] as Operand[]) {
    assert.deepEqual(one(block("TON", "x", { PT: pt })), ["typeMismatch logic.pins.PT"], `${pt}`);
  }
  assert.deepEqual(one(block("TON", "x", { PT: 1, ET: "n" })), ["typeMismatch logic.pins.ET"]);
  assert.deepEqual(one(block("TON", "x", { PT: 1, ET: 5 })), ["notWritable logic.pins.ET"]);
  assert.deepEqual(one(block("TON", "x", { PT: 1, ET: "x.ET" })), ["notWritable logic.pins.ET"]);
  assert.deepEqual(one(block("TON", "x", { PT: 1, ET: "%IW0" })), ["notWritable logic.pins.ET"]);
  // A boolean input may be left open; it stays false.
  assert.deepEqual(one(block("CTU", "x", { PV: 3 })), []);
  assert.deepEqual(one(block("CTU", "x", { PV: "i", R: "a", CV: "n" })), []);
  assert.deepEqual(one(block("CTU", "x", { PV: "t" })), ["typeMismatch logic.pins.PV"]);
  assert.deepEqual(one(block("CTU", "x", { PV: 3, CV: "i" })), ["typeMismatch logic.pins.CV"]);
});

test("a pin of an instance is read like a variable", () => {
  const counter = block("CTU", "c", { PV: 3 });
  const read = (operand: string, element = contact(operand)) =>
    errors(project(kVariables, rung(counter, coil("a")), rung(element, coil("q"))));
  assert.deepEqual(read("c.Q"), []);
  assert.deepEqual(read("c.cv", compare("c.cv", ">", 1)), []);
  assert.deepEqual(read("c.CV"), ["notBoolean logic.operand"]);
  assert.deepEqual(read("c.PV", compare("c.PV", ">", 1)), ["notReadable logic.left"]);
  assert.deepEqual(read("c.Nothing"), ["unknownPin logic.operand"]);
});

test("components wait for their turn", () => {
  const sensor = { key: 7, version: 1, type: "sht3x", instance: "ambient", pins: [] };
  assert.deepEqual(errors(project(kVariables, rung(block("sht3x", "ambient"), coil("q"))), {
    blocks: [...kStandardBlocks, sensor],
  }), ["notSupported logic.type"]);
});

test("limits of blocks", () => {
  const many = (count: number) =>
    project(
      kVariables,
      ...Array.from({ length: count }, (_, i) => rung(block("R_TRIG", `e${i}`), coil("q"))),
    );
  assert.deepEqual(errors(many(kLimits.blocks)), []);
  assert.deepEqual(errors(many(kLimits.blocks + 1)), ["tooLarge logic"]);
  // Memory bits left for the power kept by parallels that hold blocks.
  const full = Array.from({ length: kLimits.bits }, (_, i) => variable(`m${i}`));
  const nested = rung(parallel(block("R_TRIG", "e"), contact("m0")), coil("m1"));
  assert.deepEqual(errors(project(full, nested)), ["tooLarge logic"]);
});

test("a catalog that cannot be read is refused, not thrown on", () => {
  const source = project(kVariables, rung(block("TON", "x", { PT: 1 }), coil("q")));
  for (const blocks of [
    null,
    3,
    [null],
    [{ key: 1, version: 1, type: "TON" }],
    [{ key: 1, version: 1, type: "TON", pins: [null] }],
    [{ key: -1, version: 1, type: "TON", pins: [] }],
    [{ key: 1, version: 1, type: "TON", pins: [{ name: "IN", type: "X", direction: "in" }] }],
    [{ key: 1, version: 1, type: "TON", pins: Array(17).fill(kStandardBlocks[0]!.pins[0]) }],
  ]) {
    assert.deepEqual(errors(source, { blocks }), ["badCatalog "], JSON.stringify(blocks));
  }
});

describe("on the engine", { skip: compilerFound ? false : "no C++ compiler found" }, () => {
  // The editor and the board name, number and type the pins alike.
  test("the standard blocks are those of the engine", () => {
    assert.deepEqual(kStandardBlocks, engineCatalog());
  });

  // The aim of the ladder editor: a self-hold and a timer.
  test("the example of the project format", () => {
    runs(selfHold(), [
      { expect: { Motor: 0, Lamp: 0 } },
      { set: { Start: 1 }, expect: { Motor: 1, Lamp: 0 } },
      { ms: 1000, set: { Start: 0 }, expect: { Motor: 1, Lamp: 0, Elapsed: 1000 } },
      { ms: 999, expect: { Lamp: 0, Elapsed: 1999 } },
      { ms: 1, expect: { Lamp: 1, Elapsed: 2000 } },
      { set: { Stop: 1 }, expect: { Motor: 0, Lamp: 0, Elapsed: 0 } },
    ]);
  });

  test("comparisons of every kind", () => {
    const values = [-3, 0, 7];
    const operators: [string, (a: number, b: number) => boolean][] = [
      ["=", (a, b) => a === b],
      ["<>", (a, b) => a !== b],
      ["<", (a, b) => a < b],
      ["<=", (a, b) => a <= b],
      [">", (a, b) => a > b],
      [">=", (a, b) => a >= b],
    ];
    for (const type of ["INT", "DINT", "REAL"] as const) {
      const variables = [variable("w", "INT", { address: "%IW0" }), variable("x", type)];
      const networks: Network[] = [];
      const expected: Record<string, number> = {};
      values.forEach((left, i) => {
        // x is given its value by a variable that starts with it.
        variables.push(variable(`v${i}`, type, { initial: left }));
        for (const [j, [op, holds]] of operators.entries()) {
          for (const [k, right] of values.entries()) {
            if (networks.length >= 40 || (j + k + i) % 2 === 1) continue;
            const name = `r${i}_${j}_${k}`;
            variables.push(variable(name));
            networks.push(rung(compare(`v${i}`, op, right), coil(name)));
            expected[name] = holds(left, right) ? 1 : 0;
          }
        }
      });
      runs(project(variables, ...networks), [{ expect: expected }]);
    }
  });

  test("comparisons of times, booleans and negative reals", () => {
    const source = project(
      [
        variable("t", "TIME", { initial: 1500 }),
        variable("r", "REAL", { initial: -0.25 }),
        variable("yes", "BOOL", { initial: true }),
        variable("a"), variable("b"), variable("c"),
      ],
      rung(compare("t", ">", 1499), coil("a")),
      rung(compare("r", "<", 0), coil("b")),
      rung(compare("yes", "<>", false), coil("c")),
    );
    runs(source, [{ expect: { a: 1, b: 1, c: 1 } }]);
  });

  test("counters, edges and latches", () => {
    const source = project(
      [
        input("pulse", 0), input("clear", 1),
        variable("full"), variable("empty"), variable("up", "DINT"), variable("down", "DINT"),
        variable("rise"), variable("fall"), variable("set"), variable("reset"),
        variable("preset", "INT", { initial: 2 }),
      ],
      rung(contact("pulse"), coil("full", { when: block("CTU", "u", { PV: "preset", R: "clear", CV: "up" }) })),
      rung(contact("pulse"), coil("empty", { when: block("CTD", "d", { PV: 2, LD: "clear", CV: "down" }) })),
      rung(series(contact("pulse"), block("R_TRIG", "re")), coil("rise")),
      rung(series(contact("pulse"), block("F_TRIG", "fe")), coil("fall")),
      rung(series(contact("pulse"), block("SR", "s1", { R: "clear" })), coil("set")),
      rung(series(contact("pulse"), block("RS", "s2", { R1: "clear" })), coil("reset")),
    );
    runs(source, [
      { set: { clear: 1 }, expect: { up: 0, down: 2 } },
      { set: { clear: 0, pulse: 1 }, expect: { up: 1, down: 1, rise: 1, fall: 0, set: 1, reset: 1 } },
      { expect: { up: 1, rise: 0 } },
      { set: { pulse: 0 }, expect: { fall: 1, set: 1, reset: 1 } },
      { set: { pulse: 1 }, expect: { up: 2, down: 0, full: 1, empty: 1, fall: 0 } },
      { set: { clear: 1 }, expect: { set: 1, reset: 0, up: 0, down: 2 } },
    ]);
  });

  test("the timers TOF and TP", () => {
    const source = project(
      [input("go", 0), variable("off"), variable("pulse")],
      rung(series(contact("go"), block("TOF", "f", { PT: 30 })), coil("off")),
      rung(series(contact("go"), block("TP", "p", { PT: 30 })), coil("pulse")),
    );
    runs(source, [
      { set: { go: 1 }, expect: { off: 1, pulse: 1 } },
      { set: { go: 0 }, expect: { off: 1, pulse: 1 } },
      { ms: 30, expect: { off: 0, pulse: 0 } },
    ]);
  });

  test("a block gets the power to its left, whatever surrounds it", () => {
    // Q counts the edges that reach it: only when both a and (b or c) hold.
    const source = project(
      [
        input("a", 0), input("b", 1), input("c", 2),
        variable("x"), variable("y"), variable("seen", "DINT"), variable("other", "DINT"),
      ],
      rung(
        series(
          contact("a"),
          parallel(
            series(contact("b"), block("CTU", "n", { PV: 100, CV: "seen" })),
            series(block("CTU", "m", { PV: 100, CV: "other" }), contact("c")),
          ),
        ),
        coil("x"),
      ),
      rung(contact("x"), coil("y")),
    );
    runs(source, [
      { set: { b: 1 }, expect: { seen: 0, other: 0 } },
      { set: { a: 1 }, expect: { seen: 1, other: 1 } },
      { set: { b: 0 }, expect: { seen: 1, other: 1 } },
      { set: { b: 1 }, expect: { seen: 2, other: 1 } },
      { set: { a: 0 } },
      { set: { a: 1 }, expect: { seen: 3, other: 2 } },
    ]);
  });

  test("a pin read before and after its block", () => {
    const source = project(
      [input("go", 0), variable("before"), variable("after"), variable("late")],
      rung(contact("t.Q"), coil("before")),
      rung(series(contact("go"), block("TON", "t", { PT: 0 })), coil("late")),
      rung(contact("t.Q"), coil("after")),
    );
    runs(source, [
      { set: { go: 1 }, expect: { before: 0, after: 1, late: 1 } },
      { expect: { before: 1 } },
    ]);
  });

  // Random trees holding blocks, against a plain evaluation: power goes left to right.
  test("random networks with blocks", () => {
    let seed = 0x0b10c5;
    const below = (limit: number) => {
      seed = (Math.imul(seed, 1103515245) + 12345) >>> 0;
      return (seed >>> 8) % limit;
    };
    const inputs = ["i0", "i1", "i2"];
    const names = [...inputs, "m0", "m1"];
    for (let round = 0; round < 60; round++) {
      let blocks = 0;
      const tree = (depth: number): Element => {
        const choice = depth >= 5 ? 0 : below(6);
        if (choice <= 1) return contact(names[below(names.length)]!, below(2) === 1);
        if (choice === 2 && blocks < 20) {
          const name = `k${blocks++}`;
          return below(2) === 0
            ? block("R_TRIG", name)
            : block("SR", name, { R: names[below(names.length)]! });
        }
        const children = Array.from({ length: 2 + below(2) }, () => tree(depth + 1));
        return choice <= 3 ? series(...children) : parallel(...children);
      };
      const networks = Array.from({ length: 1 + below(4) }, () => {
        const outputs = Array.from({ length: 1 + below(2) }, () => {
          const made = coil(`m${below(2)}`);
          if (below(3) === 0) made.when = tree(3);
          return made;
        });
        return rung(tree(0), ...outputs);
      });
      const source = project(
        [...inputs.map((name, i) => input(name, i)), variable("m0"), variable("m1")],
        ...networks,
      );
      const values = new Map(names.map((name) => [name, false]));
      const states = new Map<string, boolean>();
      const apply = (element: Element, power: boolean): boolean => {
        switch (element.kind) {
          case "contact":
            return power && values.get(element.operand)! !== (element.negated ?? false);
          case "series":
            return element.items.reduce((left, item) => apply(item, left), power);
          case "parallel":
            // Every branch is worked out, in order.
            return element.branches.map((branch) => apply(branch, power)).includes(true);
          case "block": {
            const old = states.get(element.name) ?? false;
            if (element.type === "R_TRIG") {
              states.set(element.name, power);
              return power && !old;
            }
            const held = power || (old && !values.get(element.pins.R as string)!);
            states.set(element.name, held);
            return held;
          }
          default:
            throw new Error("not generated");
        }
      };
      const steps: Step[] = Array.from({ length: 25 }, () => {
        const set: Record<string, number> = {};
        for (const name of inputs) {
          set[name] = below(2);
          values.set(name, set[name] === 1);
        }
        for (const network of networks) {
          const main = apply(network.logic, true);
          for (const made of network.outputs) {
            const on = made.when === undefined ? main : apply(made.when, main);
            values.set(made.target, on);
          }
        }
        return {
          set,
          expect: { m0: values.get("m0") ? 1 : 0, m1: values.get("m1") ? 1 : 0 },
        };
      });
      const result = compile(source);
      // A very wide random tree may pass a limit: it must then say so.
      if (result.binary === null) {
        assert.ok(result.errors.every((e) => e.code === "tooComplex"), `round ${round}`);
        continue;
      }
      assert.equal(runOnEngine(result.binary!, steps), null, `round ${round}`);
    }
  });
});
