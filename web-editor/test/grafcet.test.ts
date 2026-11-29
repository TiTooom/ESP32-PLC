// GRAFCET programs compiled and run by the engine: the rules of their evolution, cycle by
// cycle.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { compile } from "../src/compiler/compile.ts";
import type { CompileOptions } from "../src/compiler/compile.ts";
import { kStandardBlocks } from "../src/compiler/catalog.ts";
import type { Part, Program, Project } from "../src/model/project.ts";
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
import type { Step as Scan } from "./engine.ts";
import { randomFrom } from "./random.ts";

const kInputs = ["a", "b", "c", "d"].map((name, i) => input(name, i));
const kOutputs = ["motor", "lamp"].map((name, i) => output(name, i));
const variables = [...kInputs, ...kOutputs, bit("memory")];

const of = (...programs: Program[]): Project => projectOf(variables, ...programs);
const one = (...chart: Part[]): Project => of(grafcet("Cycle", ...chart));

function binaryOf(source: Project, options?: CompileOptions) {
  const result = compile(source, options);
  assert.deepEqual(result.errors, []);
  return result;
}

// Steps are read by their names, as variables are.
function runs(source: Project, scans: Scan[]): void {
  const { binary, places } = binaryOf(source);
  const read = (name: string) =>
    /^X[0-9]+$/.test(name) ? `%D${places.get(name)!.index}` : name;
  const translated = scans.map((scan) => ({
    ...scan,
    expect: Object.fromEntries(
      Object.entries(scan.expect ?? {}).map(([name, value]) => [read(name), value]),
    ),
  }));
  assert.equal(runOnEngine(binary!, translated), null);
}

// The steps active among those named: every other one named must not be.
const active = (steps: number[], ...on: number[]) =>
  Object.fromEntries(steps.map((n) => [`X${n}`, on.includes(n) ? 1 : 0]));

const failures = (source: Project, options?: CompileOptions) => {
  const result = compile(source, options);
  assert.equal(result.binary, null);
  return result.errors.map(({ code, at }) => `${code} ${at}`);
};

describe("the evolution of a chart", { skip: !compilerFound }, () => {
  test("starts on the initial steps, then goes one transition each scan", () => {
    const x = [0, 1, 2];
    runs(one(first(0), when("1"), step(1), when("1"), step(2), when("1"), jump(0)), [
      { expect: active(x, 0) },
      { expect: active(x, 1) },
      { expect: active(x, 2) },
      { expect: active(x, 0) },
      { expect: active(x, 1) },
    ]);
  });

  test("waits for the condition of the transition", () => {
    const x = [0, 1];
    runs(one(first(0), when("a"), step(1), when("b AND NOT a"), jump(0)), [
      // A condition true from the start is taken after the first scan only.
      { set: { "%I0": 1 }, expect: active(x, 0) },
      { expect: active(x, 1) },
      { set: { "%I1": 1 }, expect: active(x, 1) },
      { set: { "%I0": 0 }, expect: active(x, 0) },
    ]);
  });

  test("ignores a transition whose step is not active", () => {
    const x = [0, 1, 2];
    runs(one(first(0), when("a"), step(1), when("b"), step(2)), [
      { expect: active(x, 0) },
      { set: { "%I1": 1 }, expect: active(x, 0) },
      // Both are true: the second one waits for the next scan.
      { set: { "%I0": 1 }, expect: active(x, 1) },
      { expect: active(x, 2) },
    ]);
  });

  test("takes one branch of a choice and joins after it", () => {
    const x = [0, 1, 2, 3];
    const source = one(
      first(0),
      choice([when("a"), step(1), when("c")], [when("b"), step(2), when("d")]),
      step(3),
      when("NOT c AND NOT d"),
      jump(0),
    );
    runs(source, [
      { expect: active(x, 0) },
      { set: { "%I1": 1 }, expect: active(x, 2) },
      { set: { "%I1": 0, "%I2": 1 }, expect: active(x, 2) },
      { set: { "%I3": 1 }, expect: active(x, 3) },
      { set: { "%I2": 0, "%I3": 0 }, expect: active(x, 0) },
    ]);
    // Two conditions true together take both branches, as the standard says.
    runs(source, [
      { expect: active(x, 0) },
      { set: { "%I0": 1, "%I1": 1 }, expect: active(x, 1, 2) },
      { set: { "%I0": 0, "%I1": 0, "%I2": 1 }, expect: active(x, 2, 3) },
    ]);
  });

  test("starts sequences together and waits for all of them", () => {
    const x = [0, 1, 2, 3, 4];
    runs(
      one(
        first(0),
        when("a"),
        together([step(1), when("b"), step(2)], [step(3), when("c"), step(4)]),
        when("d"),
        jump(0),
      ),
      [
        { expect: active(x, 0) },
        { set: { "%I0": 1 }, expect: active(x, 1, 3) },
        { set: { "%I0": 0, "%I3": 1 }, expect: active(x, 1, 3) },
        { set: { "%I1": 1 }, expect: active(x, 2, 3) },
        { expect: active(x, 2, 3) },
        { set: { "%I3": 0, "%I2": 1 }, expect: active(x, 2, 4) },
        { set: { "%I3": 1 }, expect: active(x, 0) },
      ],
    );
  });

  test("keeps active a step that is left and entered in the same scan", () => {
    const source = of(
      grafcet(
        "Cycle",
        first(0, onEntry("set", "memory"), during("lamp", "30ms/X0")),
        when("a"),
        jump(0),
      ),
      {
        name: "After",
        language: "ladder",
        networks: [
          {
            logic: { kind: "contact", operand: "b" },
            outputs: [{ kind: "reset", target: "memory" }],
          },
        ],
      },
    );
    runs(source, [
      { expect: { X0: 1, memory: 1 } },
      { set: { "%I1": 1 }, expect: { X0: 1, memory: 0, lamp: 0 } },
      // Entered again without having been left: no new activation, and its time goes on.
      { set: { "%I1": 0, "%I0": 1 }, expect: { X0: 1, memory: 0, lamp: 0 } },
      { expect: { X0: 1, memory: 0, lamp: 1 } },
      { expect: { X0: 1, memory: 0, lamp: 1 } },
    ]);
  });

  test("reads the steps of other programs", () => {
    const source = of(
      {
        name: "Before",
        language: "ladder",
        networks: [
          { logic: { kind: "contact", operand: "X10" }, outputs: [{ kind: "coil", target: "lamp" }] },
        ],
      },
      grafcet("A", first(0), when("X10 AND 20ms/X10"), step(1)),
      grafcet("B", first(9), when("a"), step(10)),
    );
    runs(source, [
      { expect: { X0: 1, X9: 1, X10: 0, lamp: 0 } },
      // The ladder comes first: it sees the step at the next scan.
      { set: { "%I0": 1 }, expect: { X10: 1, lamp: 0 } },
      { expect: { X0: 1, lamp: 1 } },
      // A runs before B: it has timed X10 since the scan after its activation.
      { expect: { X0: 1, X1: 0 } },
      { expect: { X0: 0, X1: 1 } },
    ]);
  });
});

describe("the conditions", { skip: !compilerFound }, () => {
  test("combine booleans as written", () => {
    const text = "(a XOR b) AND NOT c OR d AND TRUE AND NOT FALSE";
    const scans: Scan[] = [];
    for (let i = 0; i < 16; i++) {
      const [a, b, c, d] = [0, 1, 2, 3].map((n) => (i >> n) & 1);
      scans.push({
        set: { "%I0": a!, "%I1": b!, "%I2": c!, "%I3": d! },
        expect: { motor: ((a! ^ b!) & (c! ^ 1)) | d! },
      });
    }
    runs(one(first(0, during("motor", text))), scans);
  });

  test("see an edge during one scan", () => {
    const x = [0, 1, 2];
    const source = one(
      first(0),
      when("RE(a)"),
      step(1),
      when("RE(a)"),
      step(2),
      when("FE(a)"),
      jump(0),
    );
    runs(source, [
      { expect: active(x, 0) },
      { set: { "%I0": 1 }, expect: active(x, 1) },
      { expect: active(x, 1) },
      { set: { "%I0": 0 }, expect: active(x, 1) },
      { set: { "%I0": 1 }, expect: active(x, 2) },
      { expect: active(x, 2) },
      { set: { "%I0": 0 }, expect: active(x, 0) },
      { expect: active(x, 0) },
    ]);
    // Already true at the first scan: no edge afterwards.
    runs(source, [
      { set: { "%I0": 1 }, expect: active(x, 0) },
      { expect: active(x, 0) },
    ]);
    // The same edge in two places, and both edges of one operand.
    runs(one(first(0, during("motor", "RE(a)"), during("lamp", "FE(a) OR RE(a)"))), [
      { expect: { motor: 0, lamp: 0 } },
      { set: { "%I0": 1 }, expect: { motor: 1, lamp: 1 } },
      { expect: { motor: 0, lamp: 0 } },
      { set: { "%I0": 0 }, expect: { motor: 0, lamp: 1 } },
      { expect: { motor: 0, lamp: 0 } },
    ]);
  });

  test("time how long a step has been active", () => {
    const x = [0, 1, 2];
    runs(one(first(0), when("a"), step(1), when("30ms/X1"), step(2), when("a"), jump(0)), [
      { expect: active(x, 0) },
      { ms: 500, set: { "%I0": 1 }, expect: active(x, 1) },
      { set: { "%I0": 0 }, expect: active(x, 1) },
      { expect: active(x, 1) },
      { ms: 9, expect: active(x, 1) },
      { ms: 1, expect: active(x, 2) },
      // Entered again, the step counts from the start.
      { set: { "%I0": 1 }, expect: active(x, 0) },
      { expect: active(x, 1) },
      { ms: 29, expect: active(x, 1) },
      { ms: 1, expect: active(x, 2) },
    ]);
  });

  test("time a step of another program from when each chart sees it", () => {
    const source = of(
      grafcet("A", first(0), when("20ms/X10"), step(1)),
      grafcet("B", first(9), when("a"), step(10, during("lamp", "20ms/X10"))),
    );
    runs(source, [
      { expect: { X0: 1 } },
      { set: { "%I0": 1 }, expect: { X10: 1, lamp: 0 } },
      { expect: { X0: 1, lamp: 0 } },
      // 20 ms in its own chart; the chart before, which saw it a scan later, still waits.
      { expect: { X0: 1, lamp: 1 } },
      { expect: { X1: 1, lamp: 1 } },
    ]);
  });

  test("delay and limit a continuous action", () => {
    runs(
      one(
        first(0),
        when("a"),
        step(1, during("motor", "20ms/X1"), during("lamp", "NOT 20ms/X1")),
        when("b"),
        jump(0),
      ),
      [
        { expect: { motor: 0, lamp: 0 } },
        { set: { "%I0": 1 }, expect: { motor: 0, lamp: 1 } },
        { expect: { motor: 0, lamp: 1 } },
        { expect: { motor: 1, lamp: 0 } },
        { expect: { motor: 1, lamp: 0 } },
        { set: { "%I1": 1 }, expect: { motor: 0, lamp: 0 } },
        { set: { "%I1": 0 }, expect: { motor: 0, lamp: 1 } },
      ],
    );
  });

  test("compare numbers and times", () => {
    const source = projectOf(
      [
        ...variables,
        { name: "count", type: "DINT", initial: 5 },
        { name: "level", type: "REAL", initial: 2.5 },
      ],
      {
        name: "Timer",
        language: "ladder",
        networks: [
          {
            logic: { kind: "block", type: "TON", name: "T", pins: { PT: 1000 } },
            outputs: [{ kind: "coil", target: "memory" }],
          },
        ],
      },
      grafcet(
        "Cycle",
        first(0),
        when("count > 3 AND 2 < level AND a"),
        step(1),
        when("count = 5 AND level < 3 AND T.ET >= 20ms"),
        step(2),
      ),
    );
    runs(source, [
      { expect: { X0: 1 } },
      { set: { "%I0": 1 }, expect: { X1: 1 } },
      { expect: { X2: 1 } },
    ]);
  });
});

describe("the actions", { skip: !compilerFound }, () => {
  test("hold their target while one of their steps is active", () => {
    runs(
      one(
        first(0, during("motor", "a")),
        when("b"),
        step(1, during("motor"), during("lamp")),
        when("c"),
        step(2),
        when("d"),
        jump(0),
      ),
      [
        { expect: { motor: 0 } },
        { set: { "%I0": 1 }, expect: { motor: 1, lamp: 0 } },
        { set: { "%I0": 0 }, expect: { motor: 0 } },
        { set: { "%I1": 1 }, expect: { motor: 1, lamp: 1 } },
        { set: { "%I2": 1 }, expect: { motor: 0, lamp: 0 } },
        { set: { "%I1": 0, "%I3": 1 }, expect: { motor: 0 } },
      ],
    );
  });

  test("write once when a step becomes active or inactive", () => {
    runs(
      one(
        first(0, onEntry("set", "motor"), onExit("set", "lamp")),
        when("a"),
        step(1, onEntry("reset", "motor")),
        when("b"),
        step(2, onExit("reset", "lamp")),
        when("c"),
        jump(0),
      ),
      [
        { expect: { motor: 1, lamp: 0 } },
        { set: { "%I0": 1 }, expect: { motor: 0, lamp: 1 } },
        { set: { "%I1": 1 }, expect: { motor: 0, lamp: 1 } },
        { set: { "%I0": 0, "%I2": 1 }, expect: { motor: 1, lamp: 0 } },
      ],
    );
  });

  test("let an activation win over a deactivation of the same scan", () => {
    runs(
      one(first(0, onExit("reset", "memory")), when("a"), step(1, onEntry("set", "memory"))),
      [{ expect: { memory: 0 } }, { set: { "%I0": 1 }, expect: { memory: 1 } }],
    );
  });
});

// A random chart, with the transitions it stands for noted while it is written.
function randomChart(random: (limit: number) => number) {
  interface Link {
    from: number[];
    to: number[];
    input: number;
    negated: boolean;
  }
  const links: Link[] = [];
  let numbered = 0;
  const link = (from: number[], to: number[]): Part => {
    const input = random(4);
    const negated = random(3) === 0;
    links.push({ from, to, input, negated });
    const name = kInputs[input]!.name;
    return when(negated ? `NOT ${name}` : name);
  };
  // Writes after the step `last` and gives the step the sequence ends on. home: a step
  // that a jump from here may lead to.
  const extend = (parts: Part[], last: number, home: number, depth: number): number => {
    for (let n = 1 + random(2); n > 0 && numbered < 40; n--) {
      const kind = depth < 2 ? random(3) : 0;
      if (kind === 0) {
        const next = numbered++;
        parts.push(link([last], [next]), step(next));
        last = next;
      } else if (kind === 1) {
        const join = numbered++;
        const branches: Part[][] = [];
        for (let i = 2 + random(2); i > 0; i--) {
          if (branches.length > 0 && random(4) === 0) {
            branches.push([link([last], [home]), jump(home)]);
          } else if (random(3) === 0) {
            branches.push([link([last], [join])]);
          } else {
            const inner = numbered++;
            const branch = [link([last], [inner]), step(inner)];
            const end = extend(branch, inner, home, depth + 1);
            branch.push(link([end], [join]));
            branches.push(branch);
          }
        }
        parts.push(choice(...branches), step(join));
        last = join;
      } else {
        const heads = [numbered++, numbered++];
        parts.push(link([last], heads));
        const ends: number[] = [];
        const branches = heads.map((head) => {
          const branch: Part[] = [step(head)];
          ends.push(extend(branch, head, head, depth + 1));
          return branch;
        });
        const join = numbered++;
        parts.push(together(...branches), link(ends, [join]), step(join));
        last = join;
      }
    }
    return last;
  };
  const start = numbered++;
  const parts: Part[] = [first(start)];
  const end = extend(parts, start, start, 0);
  parts.push(link([end], [start]), jump(start));
  return { parts, links, steps: numbered };
}

test("random charts evolve as their transitions say", { skip: !compilerFound }, () => {
  const random = randomFrom(11);
  for (let round = 0; round < 40; round++) {
    const { parts, links, steps } = randomChart(random);
    const all = Array.from({ length: steps }, (_, i) => i);
    let on = new Set([0]);
    const scans: Scan[] = [{ expect: active(all, 0) }];
    const inputs = [0, 0, 0, 0];
    for (let scan = 0; scan < 40; scan++) {
      const changed = random(4);
      inputs[changed] = 1 - inputs[changed]!;
      const cleared = links.filter(
        ({ from, input, negated }) =>
          from.every((n) => on.has(n)) && Boolean(inputs[input]) !== negated,
      );
      const next = new Set(on);
      for (const { from } of cleared) for (const n of from) next.delete(n);
      for (const { to } of cleared) for (const n of to) next.add(n);
      on = next;
      scans.push({
        set: { [`%I${changed}`]: inputs[changed]! },
        expect: active(all, ...on),
      });
    }
    runs(one(...parts), scans);
  }
});

describe("what the compiler refuses in a chart", () => {
  test("values that cannot be compared", () => {
    const source = (condition: string) =>
      projectOf(
        [...variables, { name: "count", type: "DINT" }, { name: "wait", type: "TIME" }],
        grafcet("Cycle", first(0), when(condition), step(1)),
      );
    for (const condition of ["count > 1s", "count = TRUE", "a < b", "wait > count", "1s = 1s"]) {
      assert.deepEqual(failures(source(condition)), ["typeMismatch chart[1].condition"]);
    }
    for (const condition of ["wait > 1s", "wait > 500", "a = b", "count <> -2", "1.5 > 1"]) {
      assert.deepEqual(compile(source(condition)).errors, [], condition);
    }
    assert.equal(compile(source("count > 1s")).errors[0]!.program, "Cycle");
  });

  test("points that the board does not have", () => {
    const source = one(first(0, during("%Q9"), during("motor", "%I7")), when("RE(%I5)"), step(1));
    assert.deepEqual(failures(source, { board: { inputs: 4, outputs: 2 } }).sort(), [
      "noSuchPoint chart[0].actions[0].target",
      "noSuchPoint chart[0].actions[1].when",
      "noSuchPoint chart[1].condition",
    ]);
  });

  test("a step written by a block", () => {
    const source = of(grafcet("A", first(0)), {
      name: "B",
      language: "ladder",
      networks: [
        {
          logic: { kind: "block", type: "TON", name: "T", pins: { PT: 1, Q: "X0" } },
          outputs: [{ kind: "coil", target: "lamp" }],
        },
      ],
    });
    assert.deepEqual(failures(source), ["notWritable logic.pins.Q"]);
  });

  test("a condition that nests more than the engine works out", () => {
    const deep = (levels: number) =>
      `${"a OR b XOR a AND (".repeat(levels)}count < 1${")".repeat(levels)}`;
    const source = (levels: number) =>
      projectOf(
        [...variables, { name: "count", type: "DINT" }],
        grafcet("Cycle", first(0, during("motor", deep(levels))), when(deep(levels)), step(1)),
      );
    assert.deepEqual(compile(source(9)).errors, []);
    assert.deepEqual(failures(source(10)), [
      "tooComplex chart[1].condition",
      "tooComplex chart[0].actions[0].when",
    ]);
  });

  test("a time on a board without a timer block", () => {
    const blocks = kStandardBlocks.filter((block) => block.type !== "TON");
    const source = one(first(0), when("1s/X0"), step(1));
    assert.deepEqual(failures(source, { blocks }), ["unknownBlock chart[1].condition"]);
  });

  test("more than the engine holds", () => {
    const many: Part[] = [first(0)];
    for (let i = 1; i <= 65; i++) many.push(when(`${i}ms/X0`), step(i));
    assert.deepEqual(failures(one(...many)).map((text) => text.split(" ")[0]), ["tooLarge"]);
    // The same time of the same step takes one block.
    const shared: Part[] = [first(0)];
    for (let i = 1; i <= 100; i++) shared.push(when("1s/X0"), step(i));
    assert.deepEqual(compile(one(...shared)).errors, []);
    const chains = (count: number): Part[] => [
      first(0, ...Array.from({ length: 16 }, () => during("motor", "a AND b AND c AND d"))),
      ...Array.from({ length: count }, (_, i): Part[] => [
        when(Array.from({ length: 20 }, () => "a").join(" AND ")),
        step(i + 1),
      ]).flat(),
    ];
    assert.deepEqual(compile(one(...chains(20))).errors, []);
    assert.deepEqual(failures(one(...chains(100))).map((text) => text.split(" ")[0]), ["tooLarge"]);
  });
});

test("an empty chart and the largest one are programs", { skip: !compilerFound }, () => {
  runs(one(), [{ expect: { motor: 0 } }]);
  const largest: Part[] = [first(0, during("motor"))];
  for (let i = 1; i < 128; i++) largest.push(when("a"), step(i, during("motor")));
  runs(one(...largest), [{ expect: { motor: 1, X0: 1, X127: 0 } }]);
});

test("the steps have a place for the live view", () => {
  const { places, binary } = compile(one(first(3), when("a"), step(7)));
  assert.ok(binary);
  assert.equal(places.get("X3")!.area, "D");
  assert.equal(places.get("X7")!.area, "D");
  assert.notEqual(places.get("X3")!.index, places.get("X7")!.index);
});
