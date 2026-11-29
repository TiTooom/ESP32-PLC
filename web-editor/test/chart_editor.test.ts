// A chart in the editor: tools, forms, names and the way back.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { kStandardBlocks } from "../src/compiler/catalog.ts";
import { renameInCondition } from "../src/model/condition.ts";
import type { GrafcetProgram, Project } from "../src/model/project.ts";
import { acceptProject, newProject } from "../src/ladder/draft.ts";
import { Editor } from "../src/ladder/editor.ts";
import { chartPlace } from "../src/grafcet/view.ts";
import { text } from "../src/ui/text.ts";
import {
  bit,
  choice,
  during,
  first,
  grafcet,
  jump,
  projectOf,
  step,
  together,
  when,
} from "./charts.ts";

const context = { board: { inputs: 8, outputs: 8 }, blocks: kStandardBlocks };

function editorOf(project: Project = newProject("board")) {
  const kept: Project[] = [];
  const editor = new Editor(project, context, (next) => kept.push(next));
  return { editor, kept };
}

const chartOf = (editor: Editor, index = editor.program) =>
  (editor.project.programs[index] as GrafcetProgram).chart;
const codes = (editor: Editor) => editor.errors().map((error) => error.code);

describe("a chart in the editor", () => {
  test("is added with an initial step, under a number that is free", () => {
    const { editor } = editorOf(projectOf([bit("x1")], grafcet("A", first(0))));
    editor.addProgram("grafcet");
    assert.equal(editor.program, 1);
    assert.equal(editor.project.programs[1]!.name, "Program2");
    assert.deepEqual(chartOf(editor), [first(2)]);
    assert.deepEqual(editor.errors(), []);
  });

  test("is built with tools, and taken back", () => {
    const { editor, kept } = editorOf(projectOf([], grafcet("A", first(0))));
    assert.equal(editor.placeChart("step", { path: ["chart", 0], place: "after" }), true);
    assert.deepEqual(editor.part, ["chart", 1]);
    assert.deepEqual(chartOf(editor), [first(0), when(""), step(1)]);
    assert.deepEqual(codes(editor), ["badCondition"]);
    editor.changePart({ kind: "transition", condition: "TRUE" });
    assert.deepEqual(editor.errors(), []);
    assert.ok(editor.binary());
    assert.equal(editor.placeChart("action", { path: ["chart", 2], place: "on" }), true);
    assert.equal(editor.partNode()?.kind, "continuous");
    // A step alone waits for nothing to be typed.
    assert.equal(editor.placeChart("parallel", { path: ["chart", 2], place: "on" }), false);
    assert.equal(editor.placeChart("jump", { path: ["chart", 0], place: "after" }), false);
    const count = kept.length;
    editor.undo();
    editor.undo();
    editor.undo();
    editor.undo();
    assert.deepEqual(chartOf(editor), [first(0)]);
    editor.redo();
    assert.equal(chartOf(editor).length, 3);
    assert.equal(kept.length, count + 5);
  });

  test("removes what is selected, or says why not", () => {
    const { editor } = editorOf(
      projectOf(
        [bit("a")],
        grafcet("A", first(0), choice([when("a")], [when("a"), jump(0)]), step(1)),
      ),
    );
    editor.pickPart(["chart", 1, "branches", 0, 0]);
    editor.remove();
    assert.equal(editor.refused, "cannotRemove");
    editor.pickPart(["chart", 1, "branches", 1, 0]);
    editor.remove();
    assert.equal(editor.refused, null);
    assert.deepEqual(chartOf(editor), [first(0), when("a"), step(1)]);
    assert.equal(editor.part, null);
    editor.pickPart(["chart", 9]);
    assert.equal(editor.part, null);
  });

  test("says which other steps a removal has taken", () => {
    const { editor } = editorOf(
      projectOf(
        [bit("a")],
        grafcet(
          "A",
          first(0),
          choice([when("a"), step(1), when("a")], [when("a"), step(2), when("a")]),
          step(3),
          when("a"),
          step(4),
        ),
      ),
    );
    editor.pickPart(["chart", 1]);
    editor.remove();
    assert.deepEqual(editor.removed, [2]);
    // The step selected is not worth saying.
    editor.pickPart(["chart", 6]);
    editor.remove();
    assert.deepEqual(editor.removed, []);
    // A transition leaves with the step after it.
    editor.pickPart(["chart", 3]);
    editor.remove();
    assert.deepEqual(editor.removed, [3]);
    editor.undo();
    assert.deepEqual(editor.removed, []);
  });

  test("takes a chart that a damaged file left out of order", () => {
    const broken = [first(0), when("a"), together([step(1)], []), when("a"), jump(0)];
    const { editor } = editorOf(projectOf([bit("a"), bit("v")], grafcet("A", ...broken)));
    assert.ok(acceptProject(editor.project, "board").project);
    editor.placeChart("action", { path: ["chart", 0], place: "on" });
    editor.pickPart(["chart", 0]);
    editor.changePart({ kind: "step", number: 7, initial: true });
    editor.changeVariable(1, { name: "X1" });
    assert.equal(editor.refused, "duplicateName");
    editor.addProgram("grafcet");
    assert.equal(editor.project.programs.length, 2);
  });

  test("keeps what names a step when its number changes", () => {
    const { editor } = editorOf(
      projectOf(
        [bit("m")],
        grafcet(
          "A",
          first(0, during("m", "2s/X1 OR x1")),
          when("X1 AND NOT X10"),
          step(1),
          when("RE(X1)"),
          jump(1),
        ),
        grafcet("B", first(10)),
        {
          name: "C",
          language: "ladder",
          networks: [
            {
              logic: { kind: "contact", operand: "X1" },
              outputs: [{ kind: "coil", target: "m" }],
            },
          ],
        },
      ),
    );
    editor.pickPart(["chart", 2]);
    editor.changePart({ kind: "step", number: 5 });
    assert.deepEqual(chartOf(editor), [
      first(0, during("m", "2s/X5 OR X5")),
      when("X5 AND NOT X10"),
      step(5),
      when("RE(X5)"),
      jump(5),
    ]);
    const ladder = editor.project.programs[2] as any;
    assert.equal(ladder.networks[0].logic.operand, "X5");
    editor.changePart({ kind: "step", number: 10 });
    assert.equal(editor.refused, "duplicateStep");
    editor.changePart({ kind: "step", number: NaN });
    assert.equal(editor.refused, "badStep");
    editor.changePart({ kind: "step", number: 1000 });
    assert.equal(editor.refused, "badStep");
    assert.equal((chartOf(editor)[2] as any).number, 5);
  });

  test("renames variables and blocks in conditions and actions", () => {
    const { editor } = editorOf(
      projectOf(
        [bit("go"), bit("out")],
        grafcet(
          "A",
          first(0, during("out", "go AND not T.Q"), { kind: "set", target: "OUT", on: "activation" }),
          when("RE( go ) OR Go AND T.ET > 2s"),
          step(1),
        ),
        {
          name: "B",
          language: "ladder",
          networks: [
            {
              logic: { kind: "block", type: "TON", name: "T", pins: { PT: 5 } },
              outputs: [{ kind: "coil", target: "go" }],
            },
          ],
        },
      ),
    );
    editor.changeVariable(0, { name: "Start" });
    editor.changeVariable(1, { name: "motor" });
    assert.deepEqual(chartOf(editor, 0), [
      first(
        0,
        during("motor", "Start AND not T.Q"),
        { kind: "set", target: "motor", on: "activation" },
      ),
      when("RE( Start ) OR Start AND T.ET > 2s"),
      step(1),
    ]);
    // A variable cannot take the name of a step.
    editor.changeVariable(0, { name: "x1" });
    assert.equal(editor.refused, "duplicateName");
    editor.declare("X0");
    assert.equal(editor.refused, "duplicateName");
    editor.selectProgram(1);
    editor.select(0, ["logic"]);
    editor.change({ kind: "block", type: "TON", name: "Delay", pins: { PT: 5 } });
    assert.equal((chartOf(editor, 0)[1] as any).condition, "RE( Start ) OR Start AND Delay.ET > 2s");
  });

  test("is held by the draft", () => {
    const project = projectOf([bit("a")], grafcet("A", first(0), when(""), step(1)));
    assert.deepEqual(acceptProject(project, "board").project, project);
  });
});

test("renaming in a condition leaves keywords and the rest as typed", () => {
  const rename = (condition: string, from: string, to: string, instance = false) =>
    renameInCondition(condition, from, to, instance);
  assert.equal(rename("a AND ab OR A", "a", "b"), "b AND ab OR b");
  assert.equal(rename("re(re) AND RE", "re", "x"), "re(x) AND x");
  assert.equal(rename("and AND and", "and", "x"), "and AND and");
  assert.equal(rename("T.Q OR T", "T", "U", true), "U.Q OR T");
  assert.equal(rename("T.Q OR T", "T", "U"), "T.Q OR U");
  assert.equal(rename("  s  &&  2s/s ", "s", "q"), "  q  &&  2s/q ");
  assert.equal(rename("", "a", "b"), "");
});

test("the place of an error of a chart is said in words", () => {
  const chart = [
    first(0, during("m")),
    when("a"),
    step(1),
    choice([when("b"), jump(0)], [when("c")]),
    step(2),
  ];
  const say = (key: any, values?: any) => text("en", key, values);
  const place = (at: string) => chartPlace(say, chart, at);
  assert.equal(place("chart[0].number"), "step 0");
  assert.equal(place("chart[0].actions[0].target"), "action of step 0");
  assert.equal(place("chart[1].condition"), "transition after step 0");
  assert.equal(place("chart[3].branches[1][0].condition"), "transition after step 1");
  assert.equal(place("chart[3].branches[0][1].step"), "transition after step 1");
  assert.equal(place("chart"), "chart");
});
