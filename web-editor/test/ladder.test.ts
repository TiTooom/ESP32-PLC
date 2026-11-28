// From a project to a binary run by the engine: the values expected, cycle by cycle.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { compile } from "../src/compiler/compile.ts";
import type { CompileResult } from "../src/compiler/compile.ts";
import { kLimits } from "../src/compiler/binary.ts";
import { kMaxDepth } from "../src/model/project.ts";
import type { Coil, Element, Network, Project, Variable } from "../src/model/project.ts";
import { compilerFound, runOnEngine } from "./engine.ts";
import type { Step } from "./engine.ts";

const bit = (name: string, extra: Partial<Variable> = {}): Variable => ({
  name,
  type: "BOOL",
  ...extra,
});
const input = (name: string, index: number) => bit(name, { address: `%I${index}` });
const output = (name: string, index: number) => bit(name, { address: `%Q${index}` });

const contact = (operand: string, negated = false): Element =>
  negated ? { kind: "contact", operand, negated } : { kind: "contact", operand };
const series = (...items: Element[]): Element => ({ kind: "series", items });
const parallel = (...branches: Element[]): Element => ({ kind: "parallel", branches });
const coil = (target: string, extra: Partial<Coil> = {}): Coil => ({
  kind: "coil",
  target,
  ...extra,
});
const rung = (logic: Element, ...outputs: Coil[]): Network => ({ logic, outputs });

function project(variables: Variable[], ...programs: Network[][]): Project {
  return {
    format: 1,
    name: "Test",
    board: "board",
    variables,
    programs: programs.map((networks, i) => ({
      name: `P${i}`,
      language: "ladder",
      networks,
    })),
  };
}

function binaryOf(source: unknown): Uint8Array {
  const result = compile(source);
  assert.deepEqual(result.errors, []);
  return result.binary!;
}

function codes(result: CompileResult): string[] {
  assert.equal(result.binary === null, result.errors.length > 0);
  return result.errors.map((error) => error.code);
}

function runs(source: Project, steps: Step[]): void {
  assert.equal(runOnEngine(binaryOf(source), steps), null);
}

test("a wrong project gives its errors and no binary", () => {
  assert.deepEqual(codes(compile(null)), ["badShape"]);
  const wrong = project([bit("a")], [rung(contact("missing"), coil("a"))]);
  assert.deepEqual(codes(compile(wrong)), ["unknownName"]);
});

test("points that the board does not have", () => {
  const source = project(
    [input("a", 8)],
    [rung(contact("a"), coil("%Q7")), rung(contact("%I1"), coil("%Q8"))],
  );
  assert.deepEqual(compile(source).errors, []);
  // No board has analog points yet.
  const analog = project([], [rung(series(), coil("%Q0"))]);
  analog.variables.push({ name: "level", type: "INT", address: "%IW0" });
  assert.deepEqual(codes(compile(analog, { board: { inputs: 8, outputs: 8 } })), [
    "noSuchPoint",
  ]);
  assert.deepEqual(
    compile(analog, { board: { inputs: 8, outputs: 8, inputWords: 1 } }).errors,
    [],
  );
  const result = compile(source, { board: { inputs: 8, outputs: 8 } });
  assert.deepEqual(codes(result), ["noSuchPoint", "noSuchPoint"]);
  assert.equal(result.errors[0]!.at, "variables[0].address");
  assert.equal(result.errors[1]!.at, "outputs[0].target");
});

test("where the variables are placed", () => {
  const source = project(
    [
      input("start", 2),
      output("motor", 0),
      bit("plain"),
      bit("kept", { retain: true }),
      bit("ready", { initial: true }),
      bit("idle", { initial: false }),
      { name: "count", type: "DINT", initial: 7, access: "readwrite" },
      { name: "total", type: "DINT", retain: true },
    ],
    [],
  );
  const result = compile(source);
  assert.deepEqual(result.errors, []);
  assert.deepEqual(Object.fromEntries(result.places), {
    start: { area: "I", index: 2 },
    motor: { area: "Q", index: 0 },
    kept: { area: "M", index: 0 }, // the retained ones come first
    plain: { area: "M", index: 1 },
    idle: { area: "M", index: 2 },
    total: { area: "D", index: 0 },
    ready: { area: "D", index: 1 }, // a memory bit has no initial value
    count: { area: "D", index: 2 },
  });
  const view = new DataView(result.binary!.buffer);
  assert.equal(view.getUint16(44, true), 1, "retained bits");
  assert.equal(view.getUint16(46, true), 1, "retained cells");
});

test("the fingerprint follows the project", () => {
  const first = project([bit("a")], [rung(contact("a"), coil("a"))]);
  const hash = (source: Project) => [...binaryOf(source).subarray(16, 24)].join();
  assert.equal(hash(first), hash(structuredClone(first)));
  assert.notEqual(hash(first), hash({ ...first, name: "Other" }));
  assert.notEqual(hash(first), "0,0,0,0,0,0,0,0");
});

test("a network too deep for the stack of the engine is said, not written", () => {
  // Each level keeps a value while the next one is worked out.
  let logic = contact("a");
  for (let i = 1; i < kMaxDepth; i++) logic = parallel(contact("a"), logic);
  const deep = project(
    [bit("a")],
    [rung(contact("a"), coil("a", { when: logic }), coil("a", { kind: "set", when: logic }))],
  );
  const result = compile(deep);
  assert.deepEqual(codes(result), ["tooComplex"]);
  assert.equal(result.errors[0]!.network, 0);
});

test("a program too large is said, not written", () => {
  const many = project(
    [bit("a")],
    Array.from({ length: 400 }, () => rung(series(...Array(8).fill(contact("a", true))), coil("a"))),
  );
  assert.ok(codes(compile(many)).includes("tooLarge"));
});

describe("on the engine", { skip: compilerFound ? false : "no C++ compiler found" }, () => {
  test("a self-hold", () => {
    const source = project(
      [input("start", 0), input("stop", 1), output("motor", 0)],
      [
        rung(
          series(parallel(contact("start"), contact("motor")), contact("stop", true)),
          coil("motor"),
        ),
      ],
    );
    runs(source, [
      { expect: { motor: 0 } },
      { set: { start: 1 }, expect: { motor: 1 } },
      { set: { start: 0 }, expect: { motor: 1 } },
      { set: { stop: 1 }, expect: { motor: 0 } },
      { set: { stop: 0 }, expect: { motor: 0 } },
      { set: { start: 1, stop: 1 }, expect: { motor: 0 } },
    ]);
  });

  test("set, reset and the order of the outputs", () => {
    const source = project(
      [input("on", 0), input("off", 1), bit("lamp"), bit("last")],
      [
        rung(contact("on"), coil("lamp", { kind: "set" })),
        rung(contact("off"), coil("lamp", { kind: "reset" })),
        rung(contact("lamp"), coil("last")),
      ],
    );
    runs(source, [
      { expect: { lamp: 0 } },
      { set: { on: 1 }, expect: { lamp: 1, last: 1 } },
      { set: { on: 0 }, expect: { lamp: 1 } },
      { set: { off: 1 }, expect: { lamp: 0, last: 0 } },
      { set: { on: 1 }, expect: { lamp: 0 } }, // the reset comes after
      { set: { off: 0 }, expect: { lamp: 1 } },
    ]);
  });

  test("the power of a network is that of its start, for every output", () => {
    // The first output changes what the contact reads: the others must not see it.
    const source = project(
      [bit("a", { initial: true }), bit("b"), bit("c"), bit("d")],
      [
        rung(
          contact("a"),
          coil("a", { negated: true }),
          coil("b"),
          coil("c", { negated: true }),
          coil("d", { kind: "set", when: contact("a", true) }),
        ),
      ],
    );
    runs(source, [
      { expect: { a: 0, b: 1, c: 0, d: 1 } },
      { expect: { a: 1, b: 0, c: 1, d: 1 } },
    ]);
  });

  test("conditions of outputs and an empty wire", () => {
    const source = project(
      [input("a", 0), input("b", 1), output("always", 0), output("both", 1)],
      [
        rung(series(), coil("always")),
        rung(contact("a"), coil("both", { when: contact("b") })),
      ],
    );
    runs(source, [
      { expect: { always: 1, both: 0 } },
      { set: { a: 1 }, expect: { both: 0 } },
      { set: { b: 1 }, expect: { both: 1 } },
      { set: { a: 0 }, expect: { both: 0 } },
    ]);
  });

  test("networks and programs run in order, in the same cycle", () => {
    const source = project(
      [input("go", 0), bit("one"), bit("two"), output("three", 0), bit("late")],
      [
        rung(contact("go"), coil("one")),
        rung(contact("one"), coil("two")),
        rung(contact("three"), coil("late")), // written by the next program
      ],
      [rung(contact("two"), coil("three"))],
    );
    runs(source, [
      { set: { go: 1 }, expect: { one: 1, two: 1, three: 1, late: 0 } },
      { expect: { late: 1 } },
    ]);
  });

  // Random networks against a plain evaluation of the same tree.
  test("random networks", () => {
    let seed = 0x00c0de17;
    const below = (limit: number) => {
      seed = (Math.imul(seed, 1103515245) + 12345) >>> 0;
      return (seed >>> 8) % limit;
    };
    const names = ["i0", "i1", "i2", "i3", "m0", "m1", "q0", "q1"];
    const writable = names.slice(4);
    // branch: an element of a parallel, which may not be an empty wire.
    const tree = (depth: number, branch = false): Element => {
      const choice = depth >= 5 ? 0 : below(4);
      if (choice <= 1) return contact(names[below(names.length)]!, below(2) === 1);
      const children = Array.from({ length: 2 + below(2) }, () =>
        tree(depth + 1, choice === 3),
      );
      if (choice === 3) return parallel(...children);
      return series(...(!branch && below(10) === 0 ? [] : children));
    };
    const power = (element: Element, values: Map<string, boolean>): boolean => {
      switch (element.kind) {
        case "contact":
          return values.get(element.operand)! !== (element.negated ?? false);
        case "series":
          return element.items.every((item) => power(item, values));
        case "parallel":
          return element.branches.some((branch) => power(branch, values));
        default:
          throw new Error("not generated");
      }
    };
    for (let round = 0; round < 60; round++) {
      const networks = Array.from({ length: 1 + below(5) }, () => {
        const outputs = Array.from({ length: 1 + below(3) }, () => {
          const kind = (["coil", "coil", "set", "reset"] as const)[below(4)]!;
          const made = coil(writable[below(writable.length)]!, { kind });
          if (kind === "coil" && below(3) === 0) made.negated = true;
          if (below(4) === 0) made.when = tree(3);
          return made;
        });
        return rung(tree(0), ...outputs);
      });
      const source = project(
        [
          input("i0", 0),
          input("i1", 1),
          input("i2", 2),
          input("i3", 3),
          bit("m0"),
          bit("m1", { initial: true }),
          output("q0", 0),
          output("q1", 1),
        ],
        networks,
      );
      const values = new Map(names.map((name) => [name, name === "m1"]));
      const steps: Step[] = Array.from({ length: 20 }, () => {
        const set: Record<string, number> = {};
        for (const name of names.slice(0, 4)) {
          set[name] = below(2);
          values.set(name, set[name] === 1);
        }
        for (const network of networks) {
          const main = power(network.logic, values);
          // Conditions are worked out as the outputs come.
          for (const made of network.outputs) {
            const on = main && (made.when === undefined || power(made.when, values));
            if (made.kind === "coil") values.set(made.target, on !== (made.negated ?? false));
            else if (on) values.set(made.target, made.kind === "set");
          }
        }
        return {
          set,
          expect: Object.fromEntries(writable.map((name) => [name, values.get(name) ? 1 : 0])),
        };
      });
      assert.doesNotThrow(() => runs(source, steps), `round ${round}`);
    }
  });

  test("the largest program that fits is accepted by the engine, one more is not", () => {
    // 24 instructions each, one left for the end.
    const most = Math.floor((kLimits.instructions - 1) / 24);
    const many = (count: number) =>
      project(
        [bit("a")],
        Array.from({ length: count }, () =>
          rung(series(...Array(8).fill(contact("a", true))), coil("a")),
        ),
      );
    runs(many(most), [{ expect: { a: 0 } }]);
    assert.deepEqual(codes(compile(many(most + 1))), ["tooLarge"]);
  });
});
