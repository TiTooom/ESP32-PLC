// The drawing of a chart: nothing hides anything, and every link joins what it should.
import assert from "node:assert/strict";
import { test } from "node:test";

import { kChartTools, putTool, targetsOf } from "../src/grafcet/edit.ts";
import { layout, zonesOf } from "../src/grafcet/layout.ts";
import type { ChartDrawing } from "../src/grafcet/layout.ts";
import { pathText } from "../src/ladder/edit.ts";
import type { Part } from "../src/model/project.ts";
import { choice, during, first, jump, onEntry, step, together, when } from "./charts.ts";
import { randomFrom } from "./random.ts";

interface Room {
  x: number;
  y: number;
  w: number;
  h: number;
}

const overlap = (a: Room, b: Room) =>
  a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;

function sound(chart: Part[]): ChartDrawing {
  const drawing = layout(chart);
  const where = JSON.stringify(chart);
  drawing.boxes.forEach((box, i) => {
    assert.ok(box.x >= 0 && box.y >= 0, `outside: ${pathText(box.path)} ${where}`);
    assert.ok(box.x + box.w <= drawing.width, `too wide: ${pathText(box.path)} ${where}`);
    assert.ok(box.y + box.h <= drawing.height, `too high: ${pathText(box.path)} ${where}`);
    for (const other of drawing.boxes.slice(i + 1)) {
      assert.ok(
        !overlap(box, other),
        `${pathText(box.path)} over ${pathText(other.path)} in ${where}`,
      );
    }
  });
  for (const tool of kChartTools) {
    const zones = zonesOf(drawing, tool, targetsOf(chart, tool));
    zones.forEach(({ at }, i) => {
      const inside = at.x >= 0 && at.y >= 0 && at.x <= drawing.width && at.y <= drawing.height;
      assert.ok(inside, `${tool}: a point outside ${where}`);
      for (const other of zones.slice(i + 1)) {
        const apart = Math.max(Math.abs(at.x - other.at.x), Math.abs(at.y - other.at.y));
        assert.ok(apart >= 16, `${tool}: two points on one another in ${where}`);
      }
    });
  }
  return drawing;
}

// True if the wires and rails join two points.
function joined(drawing: ChartDrawing, from: [number, number], to: [number, number]) {
  const segments = [
    ...drawing.wires,
    ...drawing.rails.map(({ x1, x2, y }) => ({ x1, y1: y, x2, y2: y })),
    // A link goes through a step and a transition.
    ...drawing.boxes
      .filter((box) => box.node.kind === "transition" || box.node.kind === "step")
      .map((box) => ({ x1: box.axis, y1: box.y, x2: box.axis, y2: box.y + box.h })),
  ];
  const holds = (s: (typeof segments)[number], [x, y]: [number, number]) =>
    x >= Math.min(s.x1, s.x2) && x <= Math.max(s.x1, s.x2) &&
    y >= Math.min(s.y1, s.y2) && y <= Math.max(s.y1, s.y2);
  const touch = (a: (typeof segments)[number], b: (typeof segments)[number]) =>
    holds(a, [b.x1, b.y1]) || holds(a, [b.x2, b.y2]) ||
    holds(b, [a.x1, a.y1]) || holds(b, [a.x2, a.y2]);
  const reached = new Set(segments.filter((s) => holds(s, from)));
  for (const found of reached) {
    for (const other of segments) if (touch(found, other)) reached.add(other);
  }
  return [...reached].some((s) => holds(s, to));
}

test("a sequence runs down its axis", () => {
  const drawing = sound([first(0), when("a"), step(1), when("b"), jump(0)]);
  const axes = new Set(drawing.boxes.map((box) => box.axis));
  assert.equal(axes.size, 1);
  const tops = drawing.boxes.map((box) => box.y);
  assert.deepEqual(tops, [...tops].sort((a, b) => a - b));
  const [head, last] = [drawing.boxes[0]!, drawing.boxes.at(-1)!];
  assert.ok(joined(drawing, [head.axis, head.y + head.h], [last.axis, last.y]));
});

test("branches stand side by side, and meet again", () => {
  const chart = [
    first(0, during("a long target", "2s/X0 AND NOT another_long_name"), onEntry("set", "m")),
    choice(
      [when("a very long condition AND another one OR a third"), step(1), when("b")],
      [when("c")],
      [when("d"), jump(0)],
    ),
    step(2),
    when("e"),
    together([step(3, during("x"), during("y"), during("z"))], [step(4), when("f"), step(5)]),
    when("g"),
    step(6),
  ];
  const drawing = sound(chart);
  const at = (path: string) => drawing.boxes.find((box) => pathText(box.path) === path)!;
  assert.ok(at("chart[1].branches[0][0]").axis < at("chart[1].branches[1][0]").axis);
  assert.equal(drawing.rails.length, 4);
  assert.deepEqual(
    drawing.rails.map((rail) => rail.double),
    [false, false, true, true],
  );
  // Each way of the choice reaches the step after it, except the one that jumps.
  const join = at("chart[2]");
  for (const path of ["chart[1].branches[0][2]", "chart[1].branches[1][0]"]) {
    const end = at(path);
    assert.ok(joined(drawing, [end.axis, end.y + end.h], [join.axis, join.y]), path);
  }
  // The sequences that run together all reach the transition that waits for them.
  const meet = at("chart[5]");
  for (const path of ["chart[4].branches[0][0]", "chart[4].branches[1][2]"]) {
    const end = at(path);
    assert.ok(joined(drawing, [end.axis, end.y + end.h], [meet.axis, meet.y]), path);
  }
});

test("an empty chart offers its first step", () => {
  const drawing = sound([]);
  const zones = zonesOf(drawing, "step", targetsOf([], "step"));
  assert.equal(zones.length, 1);
});

test("charts built at random are drawn without anything hiding anything", () => {
  const random = randomFrom(31);
  for (let round = 0; round < 60; round++) {
    let chart: Part[] = [];
    let next = 0;
    for (let change = 0; change < 25; change++) {
      const tool = kChartTools[random(kChartTools.length)]!;
      const targets = targetsOf(chart, tool);
      if (targets.length === 0) continue;
      chart = putTool(chart, tool, targets[random(targets.length)]!, () => next++)!.chart;
    }
    sound(chart);
  }
});
