// Code boxes in the editor, and the bench that tries one.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { Bench } from "../src/boxes/bench.ts";
import { renameInCode } from "../src/compiler/box_language.ts";
import { kStandardBlocks } from "../src/compiler/catalog.ts";
import type { CodeBox, LadderProgram, Project } from "../src/model/project.ts";
import { newProject } from "../src/ladder/draft.ts";
import { Editor } from "../src/ladder/editor.ts";
import { first, grafcet, projectOf } from "./charts.ts";

const context = { board: { inputs: 4, outputs: 4 }, blocks: kStandardBlocks };
const editorOf = (project: Project = newProject("board")) =>
  new Editor(project, context, () => {});

const counter: CodeBox = {
  name: "Count",
  kind: "block",
  pins: [
    { name: "add", type: "BOOL", direction: "in" },
    { name: "by", type: "INT", direction: "in" },
    { name: "total", type: "INT", direction: "out" },
    { name: "many", type: "BOOL", direction: "out" },
    { name: "seen", type: "DINT", direction: "memory", initial: 100 },
  ],
  code: "if (add) { total += by; seen++; } // total of by\nmany = total > 5;",
};

const using = (): Project => ({
  ...projectOf(
    [
      { name: "go", type: "BOOL" },
      { name: "n", type: "INT" },
    ],
    {
      name: "Main",
      language: "ladder",
      networks: [
        {
          logic: {
            kind: "series",
            items: [
              { kind: "contact", operand: "go" },
              { kind: "block", type: "Count", name: "c1", pins: { by: 1, total: "n" } },
              { kind: "contact", operand: "c1.many" },
            ],
          },
          outputs: [{ kind: "coil", target: "%Q0" }],
        },
      ],
    },
    grafcet(
      "Cycle",
      first(0, { kind: "call", type: "count", name: "c2", pins: { by: "c1.total" } }),
    ),
  ),
  boxes: [structuredClone(counter)],
});

const logic = (editor: Editor) =>
  (editor.project.programs[0] as LadderProgram).networks[0]!.logic as any;
const action = (editor: Editor) => (editor.project.programs[1] as any).chart[0].actions[0];

describe("code boxes in the editor", () => {
  test("a new box is empty, under a free name", () => {
    const editor = editorOf();
    editor.addBox();
    editor.addBox();
    assert.deepEqual(editor.project.boxes, [
      { name: "Box1", kind: "function", pins: [], code: "" },
      { name: "Box2", kind: "function", pins: [], code: "" },
    ]);
    assert.deepEqual(editor.errors().filter((e) => e.box !== undefined), []);
    editor.removeBox(0);
    assert.equal(editor.project.boxes!.length, 1);
    editor.undo();
    assert.equal(editor.project.boxes!.length, 2);
  });

  test("is offered as a block with its pins", () => {
    const editor = editorOf(using());
    const types = editor.blockTypes();
    assert.equal(types.length, kStandardBlocks.length + 1);
    assert.deepEqual(
      types.at(-1)!.pins.map((pin) => `${pin.direction} ${pin.name}`),
      ["in add", "in by", "out total", "out many"],
    );
    assert.deepEqual(editor.errors(), []);
  });

  test("renamed, it is followed by its calls", () => {
    const editor = editorOf(using());
    editor.changeBox(0, { name: "Totaliser" });
    assert.equal(logic(editor).items[1].type, "Totaliser");
    assert.equal(action(editor).type, "Totaliser");
    assert.deepEqual(editor.errors(), []);
    editor.changeBox(0, { name: "ton" });
    assert.equal(editor.refused, "duplicateName");
    editor.changeBox(0, { name: "1" });
    assert.equal(editor.refused, "badName");
  });

  test("a pin renamed is followed by its code and its calls", () => {
    const editor = editorOf(using());
    editor.changePin(0, 1, { name: "amount" });
    editor.changePin(0, 2, { name: "sum" });
    editor.changePin(0, 3, { name: "high" });
    const box = editor.project.boxes![0]!;
    assert.equal(
      box.code,
      "if (add) { sum += amount; seen++; } // total of by\nhigh = sum > 5;",
    );
    assert.deepEqual(logic(editor).items[1].pins, { amount: 1, sum: "n" });
    assert.equal(logic(editor).items[2].operand, "c1.high");
    assert.deepEqual(action(editor).pins, { amount: "c1.sum" });
    assert.deepEqual(editor.errors(), []);
    editor.changePin(0, 1, { name: "sum" });
    assert.equal(editor.refused, "duplicateName");
    editor.changePin(0, 1, { name: "for" });
    assert.equal(editor.refused, "badName");
  });

  test("a pin cannot take the name of a local value of the code", () => {
    const editor = editorOf(using());
    editor.changeBox(0, { code: "int n = 0; for (DINT k = 0; k < 2; k++) {} total = n;" });
    for (const name of ["n", "N", "k"]) {
      editor.changePin(0, 2, { name });
      assert.equal(editor.refused, "duplicateName", name);
      assert.equal(editor.project.boxes![0]!.pins[2]!.name, "total");
    }
    // A name the code only reads is free: the pin may be what it was waiting for.
    editor.changeBox(0, { code: "total = sum; // int sum" });
    editor.changePin(0, 1, { name: "sum" });
    assert.equal(editor.refused, null);
  });

  test("a box that shares its name leaves the calls to the other", () => {
    const project = using();
    project.boxes!.push({ ...structuredClone(counter), name: "COUNT" });
    const editor = editorOf(project);
    editor.changePin(1, 1, { name: "amount" });
    assert.deepEqual(logic(editor).items[1].pins, { by: 1, total: "n" });
    editor.changeBox(1, { name: "Other" });
    assert.equal(logic(editor).items[1].type, "Count");
    assert.equal(action(editor).type, "count");
    assert.deepEqual(editor.errors(), []);
  });

  test("pins are added, changed and removed", () => {
    const editor = editorOf(using());
    editor.addPin(0);
    assert.deepEqual(editor.project.boxes![0]!.pins.at(-1), {
      name: "pin1",
      type: "BOOL",
      direction: "in",
    });
    // A value of memory keeps its start only while it is one, of the same type.
    editor.changePin(0, 4, { type: "BOOL" });
    assert.equal(editor.project.boxes![0]!.pins[4]!.initial, undefined);
    editor.changePin(0, 4, { initial: true });
    editor.changePin(0, 4, { direction: "out" });
    assert.equal(editor.project.boxes![0]!.pins[4]!.initial, undefined);
    editor.removePin(0, 5);
    assert.equal(editor.project.boxes![0]!.pins.length, 5);
  });

  test("a function cannot keep values", () => {
    const editor = editorOf(using());
    editor.changeBox(0, { kind: "function" });
    assert.equal(editor.refused, "hasMemory");
    editor.removePin(0, 4);
    editor.changeBox(0, { kind: "function" });
    assert.equal(editor.refused, null);
    editor.changePin(0, 3, { direction: "memory" });
    assert.equal(editor.refused, "badElement");
  });

  test("instances of blocks and of calls keep their names apart", () => {
    const editor = editorOf(using());
    editor.declare("c2");
    assert.equal(editor.refused, "duplicateName");
    assert.equal(editor.freeName("c"), "c3");
    editor.selectProgram(1);
    editor.pickPart(["chart", 0, "actions", 0]);
    editor.changePart({ ...action(editor), name: "c1" });
    assert.equal(editor.refused, "duplicateName");
    editor.changePart({ ...action(editor), name: "other" });
    assert.equal(editor.refused, null);
    assert.equal(action(editor).name, "other");
  });
});

test("renaming in code leaves comments and the rest as typed", () => {
  const rename = (code: string) => renameInCode(code, "a", "b");
  assert.equal(rename("a = A + ab; // a\n/* a */ a++;"), "b = b + ab; // a\n/* a */ b++;");
  assert.equal(rename("x = abs(a) ? a : -a;"), "x = abs(b) ? b : -b;");
  assert.equal(rename("/* a"), "/* a");
});

describe("the bench of a box", () => {
  test("runs a block on values set by hand, and shows what it keeps", () => {
    const bench = new Bench();
    bench.load(counter);
    assert.equal(bench.errors.length, 0);
    assert.equal(bench.value("total"), undefined);
    bench.set("add", true);
    bench.set("by", 4);
    bench.simulation.step();
    assert.deepEqual(
      ["total", "many", "seen"].map((pin) => bench.value(pin)),
      [4, false, 101],
    );
    bench.simulation.step();
    assert.deepEqual([bench.value("total"), bench.value("many")], [8, true]);
    bench.set("add", false);
    bench.simulation.step();
    assert.equal(bench.value("total"), 8);
    bench.simulation.restart();
    bench.simulation.step();
    assert.deepEqual([bench.value("total"), bench.value("seen")], [0, 100]);
    // The values set stay through a restart.
    assert.equal(bench.given("by"), 4);
  });

  test("runs an action only while it is activated", () => {
    const bench = new Bench();
    bench.load({ ...counter, kind: "action" });
    bench.set("add", true);
    bench.set("by", 2);
    bench.simulation.step();
    assert.equal(bench.value("total"), 0);
    bench.activate(true);
    bench.simulation.step();
    bench.simulation.step();
    assert.equal(bench.value("total"), 4);
  });

  test("works out REAL and TIME values, and faults", () => {
    const bench = new Bench();
    bench.load({
      name: "F",
      kind: "function",
      pins: [
        { name: "r", type: "REAL", direction: "in" },
        { name: "t", type: "TIME", direction: "in" },
        { name: "d", type: "INT", direction: "in" },
        { name: "half", type: "REAL", direction: "out" },
        { name: "twice", type: "TIME", direction: "out" },
        { name: "q", type: "INT", direction: "out" },
      ],
      code: "half = r / 2; twice = t * 2; q = 10 / d;",
    });
    bench.set("r", 2.5);
    bench.set("t", 700);
    bench.set("d", 5);
    bench.simulation.step();
    assert.deepEqual(
      ["half", "twice", "q"].map((pin) => bench.value(pin)),
      [1.25, 1400, 2],
    );
    bench.set("d", 0);
    bench.simulation.step();
    assert.equal(bench.simulation.fault, "divisionByZero");
  });

  test("says what is wrong, and does not run it", () => {
    const bench = new Bench();
    bench.load({ ...counter, code: "oops;" });
    assert.equal(bench.simulation.ready, false);
    assert.equal(bench.errors[0]!.code, "badSyntax");
    bench.load(counter);
    assert.equal(bench.simulation.ready, true);
  });

  test("forgets what was set on a box when it is given another", () => {
    const bench = new Bench();
    bench.load(counter);
    bench.set("by", 4);
    bench.activate(true);
    bench.simulation.step();
    // The same box changed keeps what was set.
    bench.load({ ...counter, code: counter.code + " " });
    assert.equal(bench.given("by"), 4);
    // Another box with the same pins starts from nothing, its run too.
    bench.load({ ...counter, name: "Other" });
    assert.equal(bench.given("by"), 0);
    assert.equal(bench.active, false);
    assert.equal(bench.value("total"), undefined);
    assert.equal(bench.simulation.time, 0);
  });

  test("takes only what its type holds", () => {
    const bench = new Bench();
    bench.load(counter);
    bench.set("by", 40000);
    assert.equal(bench.given("by"), 0);
    bench.set("by", 1.5);
    assert.equal(bench.given("by"), 0);
    bench.set("by", -3);
    assert.equal(bench.given("by"), -3);
  });
});
