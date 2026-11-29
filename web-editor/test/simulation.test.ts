// A run in the browser: start, pause, step, restart, faults, and whole projects compared
// with the engine.
import assert from "node:assert/strict";
import { test } from "node:test";

import { compile } from "../src/compiler/compile.ts";
import type { Project } from "../src/model/project.ts";
import { Simulation, kPeriodMs } from "../src/sim/simulation.ts";
import {
  bit,
  during,
  first,
  grafcet,
  input,
  jump,
  output,
  projectOf,
  step,
  when,
} from "./charts.ts";
import { compilerFound, runOnEngine } from "./engine.ts";
import type { Step } from "./engine.ts";
import { randomFrom, randomNetwork } from "./random.ts";

const blink = () =>
  projectOf(
    [input("go", 0), output("lamp", 0)],
    grafcet("A", first(0), when("go"), step(1, during("lamp")), when("50ms/X1"), jump(0)),
  );

function loaded(source: Project) {
  const { binary, places, errors } = compile(source);
  assert.deepEqual(errors, []);
  const simulation = new Simulation();
  simulation.load(binary);
  return { simulation, binary: binary!, places };
}

test("nothing shows before the first scan, and outputs rest", () => {
  const { simulation } = loaded(blink());
  assert.equal(simulation.ready, true);
  assert.equal(simulation.values(["I0"]), null);
  assert.equal(simulation.output(0), false);
  simulation.advance(100); // not running
  assert.equal(simulation.time, 0);
});

test("runs, pauses, steps and starts again", () => {
  const { simulation } = loaded(blink());
  simulation.step();
  simulation.setInput(0, true);
  simulation.run();
  simulation.advance(30);
  assert.equal(simulation.output(0), true);
  assert.equal(simulation.time, 4 * kPeriodMs);
  simulation.pause();
  simulation.advance(1000);
  assert.equal(simulation.time, 40);
  simulation.setInput(0, false);
  simulation.run();
  simulation.advance(100);
  assert.equal(simulation.output(0), false);
  simulation.setInput(0, true);
  simulation.restart();
  assert.deepEqual([simulation.running, simulation.time, simulation.output(0)], [false, 0, false]);
  assert.equal(simulation.input(0), true);
  simulation.step();
  simulation.step();
  assert.equal(simulation.output(0), true);
});

test("a changed program starts again, the same one goes on", () => {
  const { simulation, binary } = loaded(blink());
  simulation.setInput(0, true);
  simulation.run();
  simulation.advance(40);
  simulation.load(binary.slice());
  assert.equal(simulation.time, 40);
  const other = blink();
  other.variables.push(bit("more"));
  simulation.load(compile(other).binary);
  assert.deepEqual([simulation.time, simulation.running, simulation.input(0)], [0, true, true]);
  simulation.load(null);
  assert.deepEqual([simulation.ready, simulation.running], [false, false]);
  simulation.run();
  assert.equal(simulation.running, false);
  simulation.step();
  assert.equal(simulation.values(["I0"]), null);
});

test("a program that cannot be simulated leaves nothing of the former one", () => {
  const { simulation, binary } = loaded(blink());
  simulation.run();
  simulation.advance(40);
  const unknown = binary.slice();
  unknown[36] = 1; // a text, which the simulator does not have
  simulation.load(unknown);
  assert.deepEqual([simulation.ready, simulation.running, simulation.refused], [false, false, true]);
  assert.equal(simulation.values(["I0"]), null);
  simulation.load(unknown); // asked again, the same answer
  assert.equal(simulation.refused, true);
  simulation.load(binary);
  assert.deepEqual([simulation.ready, simulation.refused, simulation.time], [true, false, 0]);
});

test("a fault stops the run until it is started again", () => {
  const divides = projectOf([{ name: "n", type: "INT" }, { name: "r", type: "INT" }], {
    name: "A",
    language: "ladder",
    networks: [
      {
        logic: { kind: "block", type: "F", name: "f", pins: { d: "n", q: "r" } },
        outputs: [{ kind: "coil", target: "%Q0" }],
      },
    ],
  });
  divides.boxes = [
    {
      name: "F",
      kind: "function",
      pins: [
        { name: "d", type: "INT", direction: "in" },
        { name: "q", type: "INT", direction: "out" },
      ],
      code: "q = 10 / d;",
    },
  ];
  const simulation = new Simulation();
  simulation.load(compile(divides).binary);
  simulation.run();
  simulation.advance(100);
  assert.deepEqual(
    [simulation.fault, simulation.running, simulation.time],
    ["divisionByZero", false, 10],
  );
  simulation.run();
  assert.equal(simulation.running, false);
  simulation.restart();
  assert.equal(simulation.fault, null);
});

test("random projects give in the browser what they give on the engine", {
  skip: !compilerFound,
}, () => {
  const random = randomFrom(83);
  for (let round = 0; round < 30; round++) {
    // Ladder networks of random shape, with contacts, comparisons and timers.
    const networks = Array.from({ length: 1 + random(4) }, () => randomNetwork(random));
    const names = new Map<string, "BOOL" | "INT" | "TIME">();
    const rename = (value: unknown, n: number): unknown => {
      if (Array.isArray(value)) return value.map((item) => rename(item, n));
      if (typeof value !== "object" || value === null) return value;
      let node = value as Record<string, any>;
      // A branch that is a wire is refused by the check: a contact takes its place.
      if (node.kind === "parallel") {
        const branches = (node.branches as any[]).map((branch) =>
          branch.kind === "series" && branch.items.length === 0
            ? { kind: "contact", operand: "wire" }
            : branch,
        );
        node = { ...node, branches };
      }
      const renamed = Object.fromEntries(
        Object.entries(node).map(([key, child]) => [key, rename(child, n)]),
      ) as Record<string, any>;
      if (node.kind === "contact") {
        renamed.operand = `n${n}${node.operand}`;
        names.set(renamed.operand, "BOOL");
      } else if (node.kind === "compare") {
        renamed.left = `n${n}${node.left}`;
        names.set(renamed.left, "INT");
      } else if (node.kind === "block") {
        renamed.name = `n${n}${node.name}`;
        if (renamed.pins.ET !== undefined) {
          renamed.pins.ET = `n${n}et`;
          names.set(renamed.pins.ET, "TIME");
        }
      } else if (node.kind === "coil") {
        renamed.target = `n${n}${node.target}`;
        names.set(renamed.target, "BOOL");
      }
      return renamed;
    };
    const renamed = networks.map((network, n) => rename(network, n)) as any[];
    // The first contacts read the inputs of the board.
    const booleans = [...names].filter(([, type]) => type === "BOOL");
    const wired = booleans.filter(([name]) => !/out\d/.test(name)).slice(0, 4);
    const variables = [...names].map(([name, type]) => {
      const point = wired.findIndex(([held]) => held === name);
      return point < 0 ? { name, type } : { name, type, address: `%I${point}` };
    });
    const source = projectOf(variables, { name: "A", language: "ladder", networks: renamed });
    const { binary, places } = compile(source);
    assert.ok(binary, JSON.stringify(compile(source).errors));
    const addresses = [...places.values()].map(({ area, index }) => `${area}${index}`);
    const simulation = new Simulation();
    simulation.load(binary);
    const steps: Step[] = [];
    for (let scan = 0; scan < 30; scan++) {
      const set: Record<string, number> = {};
      if (wired.length > 0) {
        const changed = random(wired.length);
        const on = !simulation.input(changed);
        simulation.setInput(changed, on);
        set[`%I${changed}`] = Number(on);
      }
      simulation.step();
      const values = simulation.values(addresses)!;
      const expect = Object.fromEntries(addresses.map((a, i) => [`%${a}`, values[i]!]));
      steps.push({ ms: kPeriodMs, set, expect });
    }
    assert.equal(runOnEngine(binary, steps), null);
  }
});
