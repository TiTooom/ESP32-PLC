// The places of a drawing where a tool may be put.
import assert from "node:assert/strict";
import { test } from "node:test";
import { kStandardBlocks } from "../src/compiler/catalog.ts";
import { newProject } from "../src/ladder/draft.ts";
import { Editor } from "../src/ladder/editor.ts";
import type { Tool } from "../src/ladder/editor.ts";
import { pathText } from "../src/ladder/edit.ts";
import { kGap, layout } from "../src/ladder/layout.ts";
import { kSpare, zonesOf } from "../src/ladder/zones.ts";
import type { Zone } from "../src/ladder/zones.ts";
import type { Network, Project } from "../src/model/project.ts";
import { checkShape } from "../src/model/project_check.ts";
import { randomFrom, randomNetwork } from "./random.ts";
import { ladder } from "./ladder_program.ts";

const overlap = (a: Zone, b: { x: number; y: number; w: number; h: number }) =>
  a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;

const named = (zones: Zone[]) => zones.map((zone) => `${pathText(zone.path)}|${zone.place}`);

test("an element offers before, after and below; a coil, its condition", () => {
  const network: Network = {
    logic: { kind: "contact", operand: "a" },
    outputs: [{ kind: "coil", target: "q" }],
  };
  assert.deepEqual(named(zonesOf(layout(network), false)).sort(), [
    "logic|after",
    "logic|before",
    "logic|parallel",
    "outputs[0]|condition",
  ]);
  assert.deepEqual(named(zonesOf(layout(network), true)).sort(), [
    "outputs[0]|newOutput",
    "outputs[0]|retype",
  ]);
});

test("a wire offers its own place only", () => {
  const network: Network = {
    logic: { kind: "series", items: [] },
    outputs: [{ kind: "coil", target: "q" }],
  };
  assert.deepEqual(named(zonesOf(layout(network), false)).sort(), [
    "logic|replace",
    "outputs[0]|condition",
  ]);
});

test("below is offered where nothing is drawn", () => {
  const network: Network = {
    logic: {
      kind: "parallel",
      branches: [
        { kind: "contact", operand: "a" },
        { kind: "contact", operand: "b" },
      ],
    },
    outputs: [{ kind: "coil", target: "q" }],
  };
  const below = named(zonesOf(layout(network), false)).filter((n) => n.endsWith("parallel"));
  assert.deepEqual(below, ["logic.branches[1]|parallel"]);
});

// With several outputs, what hangs after the vertical wire is one output alone.
test("a place on the wire of an output changes that output only", () => {
  const network: Network = {
    logic: { kind: "contact", operand: "a" },
    outputs: [
      { kind: "coil", target: "q1" },
      { kind: "coil", target: "q2" },
    ],
  };
  const zones = zonesOf(layout(network, 640), false);
  const at = (x: number, y: number) =>
    named(zones.filter((z) => x >= z.x && x < z.x + z.w && y >= z.y && y < z.y + z.h));
  assert.deepEqual(at(400, 32), ["outputs[0]|condition"]);
  assert.deepEqual(at(400, 96), ["outputs[1]|condition"]);
  for (let round = 0; round < 600; round++) {
    const drawing = layout(randomNetwork(randomFrom(round + 1)), round % 2 ? 640 : 0);
    const several = drawing.boxes.filter((box) => box.kind === "coil").length > 1;
    const bus = drawing.logicWidth + kGap;
    for (const zone of zonesOf(drawing, false)) {
      const where = `round ${round}: ${named([zone])}`;
      assert.ok(zone.at.x >= zone.x && zone.at.x <= zone.x + zone.w, where);
      if (!several) continue;
      if (zone.path[0] === "logic") assert.ok(zone.x + zone.w <= bus, where);
      else assert.ok(zone.x >= bus, where);
    }
  }
});

test("the place of a new output is under the whole last line", () => {
  const network: Network = {
    logic: { kind: "contact", operand: "a" },
    outputs: [
      {
        kind: "coil",
        target: "q",
        when: {
          kind: "parallel",
          branches: [
            { kind: "contact", operand: "b" },
            { kind: "contact", operand: "c" },
          ],
        },
      },
    ],
  };
  const zone = zonesOf(layout(network), true).find((z) => z.place === "newOutput")!;
  assert.equal(zone.y, 128);
});

test("zones of random networks stay in the drawing and apart", () => {
  for (let round = 0; round < 800; round++) {
    const drawing = layout(randomNetwork(randomFrom((round >> 1) + 1)), round % 2 ? 640 : 0);
    for (const output of [false, true]) {
      const zones = zonesOf(drawing, output);
      for (const [i, zone] of zones.entries()) {
        const where = `round ${round}: ${named([zone])}`;
        assert.ok(zone.x >= 0 && zone.x + zone.w <= drawing.width, where);
        assert.ok(zone.y >= 0 && zone.y + zone.h <= drawing.height + kSpare, where);
        for (const other of zones.slice(i + 1)) {
          assert.ok(!overlap(zone, other), `${where} over ${named([other])}`);
        }
        if (zone.place === "parallel" || zone.place === "newOutput") {
          assert.ok(!drawing.boxes.some((box) => overlap(zone, box)), where);
        }
      }
    }
  }
});

test("every zone of random networks takes its tools", () => {
  const context = { board: { inputs: 8, outputs: 8 }, blocks: kStandardBlocks };
  const logicTools: Tool[] = ["contact", "contactOff", "compare", "block"];
  const outputTools: Tool[] = ["coil", "coilOff", "set", "reset"];
  for (let round = 0; round < 200; round++) {
    const random = randomFrom(round + 900);
    const project: Project = newProject("b");
    ladder(project.programs[0]!).networks = [randomNetwork(random)];
    const edited = new Editor(project, context, () => {});
    for (let step = 0; step < 12; step++) {
      const network = ladder(edited.project.programs[0]!).networks[0]!;
      const output = random(3) === 0;
      const zones = zonesOf(layout(network), output);
      const zone = zones[random(zones.length)]!;
      const tools = output ? outputTools : logicTools;
      const tool = tools[random(tools.length)]!;
      const before = edited.project;
      const done = edited.place(tool, 0, zone, "TON");
      const where = `round ${round}, step ${step}: ${tool} on ${named([zone])}`;
      assert.deepEqual(checkShape(edited.project), [], where);
      if (edited.refused !== null) assert.equal(edited.refused, "tooDeep", where);
      // A coil put on a coil of the same kind changes nothing.
      else if (zone.place !== "retype") assert.notEqual(edited.project, before, where);
      if (done) assert.ok(edited.node() !== undefined, where);
    }
  }
});
