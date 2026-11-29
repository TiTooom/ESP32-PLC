// The changes of the editor on a chart: what each tool builds, and what a removal leaves.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { nodeIn, putTool, removeFrom, targetsOf } from "../src/grafcet/edit.ts";
import type { ChartPath, ChartTool, Target } from "../src/grafcet/edit.ts";
import type { Part } from "../src/model/project.ts";
import { chartFaults } from "../src/model/project_check.ts";
import { choice, during, first, jump, step, together, when } from "./charts.ts";
import { randomFrom } from "./random.ts";

const on = (...path: ChartPath): Target => ({ path, place: "on" });
const after = (...path: ChartPath): Target => ({ path, place: "after" });

const numbers = (from: number) => {
  let next = from;
  return () => next++;
};

// Puts a tool and gives the new chart, which must keep its order.
function put(chart: Part[], tool: ChartTool, target: Target, from = 7) {
  const edit = putTool(chart, tool, target, numbers(from));
  assert.ok(edit !== null, `${tool} on ${target.path.join(".")}`);
  assert.deepEqual(chartFaults(edit.chart), [], JSON.stringify(edit.chart));
  return edit;
}

const refused = (chart: Part[], tool: ChartTool, target: Target) =>
  assert.equal(putTool(chart, tool, target, numbers(7)), null, `${tool} ${target.path}`);

function removed(chart: Part[], ...path: ChartPath): Part[] {
  const edit = removeFrom(chart, path);
  assert.ok(edit !== null, path.join("."));
  assert.deepEqual(chartFaults(edit.chart), [], JSON.stringify(edit.chart));
  return edit.chart;
}

describe("the tools of a chart", () => {
  test("a step begins an empty chart", () => {
    const edit = put([], "step", on("chart"));
    assert.deepEqual(edit.chart, [first(7)]);
    assert.deepEqual(edit.selection, ["chart", 0]);
  });

  test("a step comes with its transition, wherever it goes", () => {
    const end = put([first(0)], "step", after("chart", 0));
    assert.deepEqual(end.chart, [first(0), when(""), step(7)]);
    assert.deepEqual(end.selection, ["chart", 1]);
    const chart = [first(0), when("a"), step(1)];
    assert.deepEqual(put(chart, "step", after("chart", 0)).chart, [
      first(0), when(""), step(7), when("a"), step(1),
    ]);
    const between = put(chart, "step", after("chart", 1));
    assert.deepEqual(between.chart, [first(0), when("a"), step(7), when(""), step(1)]);
    assert.deepEqual(between.selection, ["chart", 3]);
    const branches = [first(0), choice([when("a")], [when("b")]), step(1)];
    assert.deepEqual(put(branches, "step", after("chart", 1, "branches", 0, 0)).chart, [
      first(0), choice([when("a"), step(7), when("")], [when("b")]), step(1),
    ]);
    assert.deepEqual(put(branches, "step", after("chart", 1)).chart, [
      first(0), choice([when("a")], [when("b")]), step(7), when(""), step(1),
    ]);
    // Nothing comes after a jump.
    refused([first(0), when("a"), jump(0)], "step", after("chart", 2));
  });

  test("a choice opens another way beside a transition", () => {
    const chart = [first(0), when("a"), step(1)];
    const edit = put(chart, "choice", on("chart", 1));
    assert.deepEqual(edit.chart, [first(0), choice([when("a")], [when("")]), step(1)]);
    assert.deepEqual(edit.selection, ["chart", 1, "branches", 1, 0]);
    // On the head of a branch, or on the choice, one more way.
    for (const target of [on("chart", 1, "branches", 0, 0), on("chart", 1)]) {
      assert.deepEqual(put(edit.chart, "choice", target).chart[1], choice(
        [when("a")], [when("")], [when("")],
      ));
    }
    // Before a jump, both ways keep it.
    assert.deepEqual(put([first(0), when("a"), jump(0)], "choice", on("chart", 1)).chart, [
      first(0), choice([when("a"), jump(0)], [when(""), jump(0)]),
    ]);
    // A choice whose ways all jump takes another one that jumps.
    const closed = [first(0), choice([when("a"), jump(0)], [when("b"), jump(0)])];
    assert.deepEqual(put(closed, "choice", on("chart", 1)).chart[1], choice(
      [when("a"), jump(0)], [when("b"), jump(0)], [when(""), jump(0)],
    ));
    refused(chart, "choice", on("chart", 0));
    refused([first(0), when("a"), together([step(1)], [step(2)]), when("b"), step(3)],
      "choice", on("chart", 3));
  });

  test("a parallel runs another sequence beside a step", () => {
    const chart = [first(0), when("a"), step(1), when("b"), step(2)];
    const edit = put(chart, "parallel", on("chart", 2));
    assert.deepEqual(edit.chart, [
      first(0), when("a"), together([step(1)], [step(7)]), when("b"), step(2),
    ]);
    assert.deepEqual(edit.selection, ["chart", 2, "branches", 1, 0]);
    assert.deepEqual(put(edit.chart, "parallel", on("chart", 2), 8).chart[2], together(
      [step(1)], [step(7)], [step(8)],
    ));
    // At the end, the sequences need a transition and a step to meet.
    assert.deepEqual(put([first(0), when("a"), step(1)], "parallel", on("chart", 2)).chart, [
      first(0), when("a"), together([step(1)], [step(7)]), when(""), step(8),
    ]);
    refused(chart, "parallel", on("chart", 0));
    refused([first(0), when("a"), step(1), choice([when("a")], [when("b")]), step(2)],
      "parallel", on("chart", 2));
  });

  test("a jump closes a sequence", () => {
    const chart = [first(0), when("a"), step(1)];
    const edit = put(chart, "jump", after("chart", 2));
    assert.deepEqual(edit.chart, [first(0), when("a"), step(1), when(""), jump(0)]);
    assert.deepEqual(edit.selection, ["chart", 3]);
    const branches = [first(0), choice([when("a")], [when("b")]), step(1)];
    const way = put(branches, "jump", after("chart", 1, "branches", 0, 0));
    assert.deepEqual(way.chart[1], choice([when("a"), jump(0)], [when("b")]));
    assert.deepEqual(way.selection, ["chart", 1, "branches", 0, 1]);
    // The last open way keeps leading to the step after the choice.
    refused(way.chart, "jump", after("chart", 1, "branches", 1, 0));
    // In a sequence that runs with others, a jump may only close a way of a choice.
    const parallel = [
      first(0), when("a"),
      together([step(1), choice([when("a")], [when("b")]), step(2)], [step(3)]),
      when("b"), step(4),
    ];
    const inside = put(parallel, "jump", after("chart", 2, "branches", 0, 1, "branches", 0, 0));
    assert.deepEqual(nodeIn(inside.chart, [...inside.selection!]), jump(1));
    refused(parallel, "jump", after("chart", 2, "branches", 1, 0));
    refused(chart, "jump", after("chart", 0));
  });

  test("an action is added to a step", () => {
    const edit = put([first(0)], "action", on("chart", 0));
    assert.deepEqual(edit.chart, [first(0, during(""))]);
    assert.deepEqual(edit.selection, ["chart", 0, "actions", 0]);
    refused([first(0), when("a"), step(1)], "action", on("chart", 1));
    const full = [first(0, ...Array.from({ length: 16 }, () => during("m")))];
    refused(full, "action", on("chart", 0));
  });
});

test("a tool that would break a jump is not offered", () => {
  // Step 1 inside sequences that run together could no longer be jumped to.
  const chart = [first(0), when("a"), step(1), when("b"), step(2), when("c"), jump(1)];
  refused(chart, "parallel", on("chart", 2));
  assert.ok(targetsOf(chart, "parallel").every((target) => target.path[1] !== 2));
  // Step 4 is jumped to by nothing.
  put(chart, "parallel", on("chart", 4));
});

test("a chart out of order is worked on without being made worse", () => {
  // As a damaged file may give it.
  const chart = [first(0), when("a"), together([step(1)], []), when("b"), jump(0)];
  for (const tool of ["step", "choice", "parallel", "jump", "action"] as const) {
    for (const target of targetsOf(chart, tool)) put_(chart, tool, target);
  }
  const wrong = [first(0), when("a"), when("b"), step(1)];
  assert.ok(putTool(wrong, "action", on("chart", 0), numbers(7)));
});

const put_ = (chart: Part[], tool: ChartTool, target: Target) =>
  assert.ok(putTool(chart, tool, target, numbers(7)));

describe("a removal", () => {
  test("takes a step with its transition", () => {
    const chart = [first(0), when("a"), step(1), when("b"), step(2)];
    assert.deepEqual(removed(chart, "chart", 2), [first(0), when("a"), step(2)]);
    assert.deepEqual(removed(chart, "chart", 4), [first(0), when("a"), step(1)]);
    assert.deepEqual(removed(chart, "chart", 3), [first(0), when("a"), step(1)]);
    assert.deepEqual(removed([first(0)], "chart", 0), []);
  });

  test("gives the chart another initial step", () => {
    const chart = [first(0), when("a"), step(1)];
    assert.deepEqual(removed(chart, "chart", 0), [first(1)]);
  });

  test("takes a jump with what led to it", () => {
    const chart = [first(0), when("a"), step(1), when("b"), jump(0)];
    assert.deepEqual(removed(chart, "chart", 4), [first(0), when("a"), step(1)]);
  });

  test("takes an action", () => {
    const chart = [first(0, during("a"), during("b"))];
    assert.deepEqual(removed(chart, "chart", 0, "actions", 0), [first(0, during("b"))]);
    assert.deepEqual(removed(removed(chart, "chart", 0, "actions", 0), "chart", 0, "actions", 0), [
      first(0),
    ]);
  });

  test("takes a branch, and the choice left with one", () => {
    const chart = [first(0), choice([when("a")], [when("b")], [when("c")]), step(1)];
    assert.deepEqual(removed(chart, "chart", 1, "branches", 1, 0)[1], choice(
      [when("a")], [when("c")],
    ));
    const two = [first(0), choice([when("a")], [when("b"), step(2), when("c")]), step(1)];
    assert.deepEqual(removed(two, "chart", 1, "branches", 0, 0), [
      first(0), when("b"), step(2), when("c"), step(1),
    ]);
    // A whole structure: its first branch stays.
    assert.deepEqual(removed(two, "chart", 1), [first(0), when("a"), step(1)]);
  });

  test("takes a sequence that ran with others", () => {
    const chart = [first(0), when("a"), together([step(1)], [step(2)]), when("b"), step(3)];
    assert.deepEqual(removed(chart, "chart", 2, "branches", 1, 0), [
      first(0), when("a"), step(1), when("b"), step(3),
    ]);
    assert.deepEqual(removed(chart, "chart", 2), [
      first(0), when("a"), step(1), when("b"), step(3),
    ]);
  });

  test("is refused when it would break the order", () => {
    const chart = [first(0), choice([when("a")], [when("b"), jump(0)]), step(1)];
    assert.equal(removeFrom(chart, ["chart", 1, "branches", 0, 0]), null);
    assert.equal(removeFrom(chart, ["chart", 9]), null);
  });
});

test("whatever the tools and the removals, the order is kept", () => {
  const tools: ChartTool[] = ["step", "step", "step", "choice", "parallel", "jump", "action"];
  const random = randomFrom(23);
  const seen = new Set<string>();
  for (let round = 0; round < 150; round++) {
    let chart: Part[] = [];
    let next = 0;
    for (let change = 0; change < 60; change++) {
      const where = `round ${round}, change ${change}`;
      if (random(4) === 0 && chart.length > 0) {
        const paths = placesOf(chart);
        const path = paths[random(paths.length)]!;
        const edit = removeFrom(chart, path);
        if (edit !== null) chart = edit.chart;
      } else {
        const tool = tools[random(tools.length)]!;
        const targets = targetsOf(chart, tool);
        if (targets.length === 0) continue;
        const target = targets[random(targets.length)]!;
        const before = JSON.stringify(chart);
        const edit = putTool(chart, tool, target, () => next++);
        assert.ok(edit !== null, `${where}: an offered place refused`);
        assert.equal(JSON.stringify(chart), before, `${where}: changed in place`);
        assert.ok(edit.selection === null || nodeIn(edit.chart, edit.selection), where);
        chart = edit.chart;
        seen.add(tool);
      }
      // A removal may leave a jump to a step that is gone: it is listed as an error.
      const faults = chartFaults(chart).filter((code) => code !== "unknownStep");
      assert.deepEqual(faults, [], `${where}: ${JSON.stringify(chart)}`);
    }
  }
  assert.equal(seen.size, 5);
});

// Every part and action of a chart.
function placesOf(chart: Part[]): ChartPath[] {
  const found: ChartPath[] = [];
  const walk = (parts: Part[], at: ChartPath) => {
    parts.forEach((part, i) => {
      const path = [...at, i];
      found.push(path);
      if (part.kind === "step") {
        part.actions?.forEach((_, j) => found.push([...path, "actions", j]));
      } else if (part.kind === "choice" || part.kind === "parallel") {
        part.branches.forEach((branch, j) => walk(branch, [...path, "branches", j]));
      }
    });
  };
  walk(chart, ["chart"]);
  return found;
}
