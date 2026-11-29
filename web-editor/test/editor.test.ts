// The project being edited: changes, what they refuse, undo, and the program they make.
import assert from "node:assert/strict";
import { describe, test } from "node:test";
import { kStandardBlocks } from "../src/compiler/catalog.ts";
import { compile } from "../src/compiler/compile.ts";
import { newProject, openDraft, readDraft } from "../src/ladder/draft.ts";
import { Editor } from "../src/ladder/editor.ts";
import { nodeAt, pathText } from "../src/ladder/edit.ts";
import type { Path } from "../src/ladder/edit.ts";
import type { Block, Coil, Contact, Network, Project } from "../src/model/project.ts";
import { checkShape } from "../src/model/project_check.ts";
import { compilerFound, runOnEngine } from "./engine.ts";
import { randomFrom } from "./random.ts";
import { ladder } from "./ladder_program.ts";

const context = { board: { inputs: 8, outputs: 8 }, blocks: kStandardBlocks };

function editor(project: Project = newProject("board")) {
  const saved: Project[] = [];
  return { edited: new Editor(project, context, (kept) => saved.push(kept)), saved };
}

const network = (edited: Editor, index = 0): Network =>
  ladder(edited.project.programs[edited.program]!).networks[index]!;
const selected = (edited: Editor) =>
  edited.selection === null ? null : pathText(edited.selection.path);
const codes = (edited: Editor) => edited.errors().map((error) => error.code);

// Selects a place, then gives it its operand.
function name(edited: Editor, path: Path, operand: string, index = 0): void {
  edited.select(index, path);
  const node = edited.node()!;
  edited.change(
    node.kind === "contact"
      ? { ...node, operand }
      : ({ ...(node as Coil), target: operand } as Coil),
  );
}

function variable(edited: Editor, wanted: string, patch: object = {}): void {
  edited.declare(wanted);
  const index = edited.project.variables.findIndex((found) => found.name === wanted);
  edited.changeVariable(index, patch);
}

// The self-hold and the delayed lamp of the example, built step by step.
function buildSelfHold(): Editor {
  const { edited } = editor();
  variable(edited, "Start", { address: "%I0" });
  variable(edited, "Stop", { address: "%I1" });
  variable(edited, "Motor", { address: "%Q0" });
  variable(edited, "Lamp", { address: "%Q1" });
  variable(edited, "Delay", { type: "TIME" });
  edited.changeVariable(4, { initial: 2000 });

  edited.select(0, ["logic"]);
  edited.add("contact", "after");
  name(edited, ["logic"], "Start");
  edited.add("contact", "parallel");
  name(edited, ["logic", "branches", 1], "Motor");
  edited.select(0, ["logic"]);
  edited.add("contact", "after");
  name(edited, ["logic", "items", 1], "Stop");
  edited.change({ ...(edited.node() as Contact), negated: true });
  name(edited, ["outputs", 0], "Motor");

  edited.addNetwork();
  edited.select(1, ["logic"]);
  edited.add("contact", "after");
  name(edited, ["logic"], "Motor", 1);
  edited.add("block", "after", "TON");
  edited.change({ ...(edited.node() as Block), pins: { PT: "Delay" } });
  name(edited, ["outputs", 0], "Lamp", 1);
  return edited;
}

describe("editor", () => {
  test("a new project can be held, and says what is left to write", () => {
    const project = newProject("board");
    assert.deepEqual(checkShape(project), []);
    assert.equal(project.board, "board");
    const { edited, saved } = editor(project);
    assert.deepEqual(codes(edited), ["badOperand"]); // the coil has no target
    assert.equal(edited.canUndo, false);
    assert.deepEqual(saved, []);
  });

  test("builds the self-hold of the example", () => {
    const edited = buildSelfHold();
    assert.deepEqual(edited.errors(), []);
    assert.equal(edited.refused, null);
    assert.deepEqual(network(edited).logic, {
      kind: "series",
      items: [
        {
          kind: "parallel",
          branches: [
            { kind: "contact", operand: "Start" },
            { kind: "contact", operand: "Motor" },
          ],
        },
        { kind: "contact", operand: "Stop", negated: true },
      ],
    });
    assert.equal((network(edited, 1).logic as any).items[1].name, "TON1");
  });

  test("what it builds runs on the engine", { skip: !compilerFound && "g++ not found" }, () => {
    const result = compile(buildSelfHold().project, context);
    assert.deepEqual(result.errors, []);
    assert.equal(
      runOnEngine(result.binary!, [
        { expect: { Motor: 0, Lamp: 0 } },
        { set: { Start: 1 }, expect: { Motor: 1, Lamp: 0 } },
        { set: { Start: 0 }, expect: { Motor: 1, Lamp: 0 } },
        { ms: 1980, expect: { Lamp: 0 } },
        { ms: 20, expect: { Motor: 1, Lamp: 1 } },
        { set: { Stop: 1 }, expect: { Motor: 0, Lamp: 0 } },
      ]),
      null,
    );
  });

  test("every change is saved, and can be taken back and made again", () => {
    const { edited, saved } = editor();
    edited.select(0, ["logic"]);
    edited.add("contact", "after");
    const added = edited.project;
    assert.equal(saved.at(-1), added);
    assert.equal(edited.canUndo, true);
    edited.add("contact", "after");
    edited.undo();
    assert.equal(edited.project, added);
    assert.equal(saved.at(-1), added);
    assert.equal(selected(edited), "logic");
    assert.equal(edited.canRedo, true);
    edited.redo();
    assert.equal(selected(edited), "logic.items[1]");
    edited.undo();
    edited.add("compare", "after");
    assert.equal(edited.canRedo, false);
    for (let i = 0; i < 5; i++) edited.undo();
    assert.deepEqual(edited.project, newProject("board"));
    assert.equal(edited.canUndo, false);
  });

  test("selecting changes nothing and saves nothing", () => {
    const { edited, saved } = editor();
    edited.select(0, ["logic"]);
    edited.select(0, ["outputs", 0]);
    edited.deselect();
    edited.select(7, ["logic"]);
    edited.select(0, ["logic", "items", 4]);
    assert.equal(edited.selection, null);
    assert.deepEqual(saved, []);
    assert.equal(edited.canUndo, false);
  });

  test("without a selection, nothing is added or removed", () => {
    const { edited, saved } = editor();
    edited.add("contact", "after");
    edited.remove();
    assert.deepEqual(saved, []);
  });

  test("a name that cannot be one is refused, and says why", () => {
    const { edited } = editor();
    variable(edited, "Motor");
    variable(edited, "Pump");
    const before = edited.project;
    for (const [wanted, code] of [
      ["2fast", "badName"],
      ["true", "badName"],
      ["a b", "badName"],
      ["motor", "duplicateName"],
    ] as const) {
      edited.changeVariable(1, { name: wanted });
      assert.equal(edited.refused, code, wanted);
      assert.equal(edited.project, before, wanted);
    }
    edited.changeVariable(0, { name: "MOTOR" }); // only the case of its own name
    assert.equal(edited.refused, null);
    edited.declare("pump");
    assert.equal(edited.project.variables.length, 2);
  });

  test("a renamed variable is renamed wherever it is read or written", () => {
    const edited = buildSelfHold();
    edited.changeVariable(2, { name: "Drive" });
    edited.changeVariable(4, { name: "Wait" });
    assert.deepEqual(edited.errors(), []);
    const text = JSON.stringify(edited.project);
    assert.doesNotMatch(text, /"Motor"|"Delay"/);
    assert.equal((network(edited, 1).logic as any).items[1].pins.PT, "Wait");
    assert.equal((network(edited).outputs[0] as Coil).target, "Drive");
  });

  test("a renamed block keeps its pins readable, and takes no name in use", () => {
    const edited = buildSelfHold();
    edited.addNetwork();
    edited.select(2, ["logic"]);
    edited.add("contact", "after");
    name(edited, ["logic"], "ton1.Q", 2);
    name(edited, ["outputs", 0], "Lamp", 2);
    edited.select(1, ["logic", "items", 1]);
    edited.change({ ...(edited.node() as Block), name: "Blink" });
    assert.equal((network(edited, 2).logic as Contact).operand, "Blink.Q");
    assert.deepEqual(edited.errors(), []);
    edited.change({ ...(edited.node() as Block), name: "motor" });
    assert.equal(edited.refused, "duplicateName");
    edited.changeVariable(0, { name: "blink" });
    assert.equal(edited.refused, "duplicateName");
  });

  test("a change that changes nothing is not noted", () => {
    const { edited, saved } = editor();
    edited.select(0, ["outputs", 0]);
    edited.add("contact", "parallel"); // the output has no condition
    assert.deepEqual(saved, []);
    assert.equal(edited.canUndo, false);
    assert.equal(selected(edited), "outputs[0]");
  });

  test("a drag between places of different lines does nothing", () => {
    const { edited, saved } = editor();
    edited.select(0, ["logic"]);
    edited.add("contact", "after");
    edited.add("contact", "after");
    const before = edited.project;
    const done = edited.place(
      "contact",
      0,
      { path: ["logic", "items", 1], place: "parallel" },
      "",
      ["outputs", 0],
    );
    assert.equal(done, false);
    assert.equal(edited.project, before);
    assert.equal(saved.at(-1), before);
  });

  test("blocks take names that are free", () => {
    const { edited } = editor();
    variable(edited, "ton1");
    edited.select(0, ["logic"]);
    edited.add("block", "after", "TON");
    edited.add("block", "after", "TON");
    edited.add("block", "after", "R_TRIG");
    const items = (network(edited).logic as any).items.map((item: Block) => item.name);
    assert.deepEqual(items, ["TON2", "TON3", "R_TRIG1"]);
  });

  test("an address decides the type; a type drops what no longer fits", () => {
    const { edited } = editor();
    variable(edited, "a", { type: "TIME" });
    edited.changeVariable(0, { initial: 100000 });
    edited.changeVariable(0, { retain: true });
    edited.changeVariable(0, { type: "INT" });
    assert.deepEqual(edited.project.variables[0], { name: "a", type: "INT", retain: true });
    edited.changeVariable(0, { initial: 5 });
    edited.changeVariable(0, { address: "%I3" });
    assert.deepEqual(edited.project.variables[0], { name: "a", type: "BOOL", address: "%I3" });
    edited.changeVariable(0, { address: "%QW1" });
    assert.equal(edited.project.variables[0]!.type, "INT");
    // The type of a point is that of its address: it cannot be changed under it.
    const bound = edited.project;
    edited.changeVariable(0, { type: "REAL" });
    assert.equal(edited.refused, "badAddress");
    assert.equal(edited.project, bound);
    edited.changeVariable(0, { address: "" });
    edited.changeVariable(0, { type: "REAL" });
    assert.deepEqual(edited.project.variables[0], { name: "a", type: "REAL" });
    edited.changeVariable(0, { address: "%X1" });
    assert.equal(edited.refused, "badAddress");
    edited.changeVariable(0, { initial: "word" as any });
    assert.equal(edited.refused, "badInitial");
    edited.changeVariable(0, { comment: "Speed" });
    edited.changeVariable(0, { comment: "" });
    assert.deepEqual(edited.project.variables[0], { name: "a", type: "REAL" });
    edited.removeVariable(0);
    assert.deepEqual(edited.project.variables, []);
  });

  test("a variable is opened to the outside, an input to reading only", () => {
    const { edited } = editor();
    variable(edited, "a", { type: "INT" });
    edited.changeVariable(0, { access: "readwrite" });
    assert.deepEqual(edited.project.variables[0], { name: "a", type: "INT", access: "readwrite" });
    // What becomes an input can only be read.
    edited.changeVariable(0, { address: "%IW0" });
    assert.deepEqual(edited.project.variables[0], {
      name: "a",
      type: "INT",
      address: "%IW0",
      access: "read",
    });
    const bound = edited.project;
    edited.changeVariable(0, { access: "readwrite" });
    assert.equal(edited.refused, "badAccess");
    assert.equal(edited.project, bound);
    // Closed is what a variable is without a word.
    edited.changeVariable(0, { access: "internal" });
    assert.deepEqual(edited.project.variables[0], { name: "a", type: "INT", address: "%IW0" });
    edited.changeVariable(0, { access: "read", address: "%QW0" });
    edited.changeVariable(0, { access: "readwrite" });
    assert.equal(edited.project.variables[0]!.access, "readwrite");
  });

  test("networks are added after the selected one, moved and removed", () => {
    const { edited } = editor();
    const comment = (index: number) => network(edited, index).comment;
    edited.commentNetwork(0, "first");
    edited.addNetwork();
    edited.commentNetwork(1, "last");
    edited.select(0, ["logic"]);
    edited.addNetwork();
    edited.commentNetwork(1, "middle");
    assert.deepEqual([0, 1, 2].map(comment), ["first", "middle", "last"]);
    edited.select(2, ["outputs", 0]);
    edited.moveNetwork(2, -1);
    assert.deepEqual([0, 1, 2].map(comment), ["first", "last", "middle"]);
    assert.equal(edited.selection!.network, 1);
    const before = edited.project;
    edited.moveNetwork(0, -1);
    edited.moveNetwork(2, 1);
    assert.equal(edited.project, before);
    edited.removeNetwork(1);
    assert.equal(edited.selection, null);
    edited.removeNetwork(1);
    edited.removeNetwork(0);
    assert.deepEqual(ladder(edited.project.programs[0]!).networks, []);
    edited.addNetwork();
    assert.equal(ladder(edited.project.programs[0]!).networks.length, 1);
  });

  test("programs are added, renamed and removed, never the last one", () => {
    const { edited } = editor();
    edited.addProgram();
    assert.equal(edited.program, 1);
    edited.renameProgram("program1");
    assert.equal(edited.refused, "duplicateName");
    edited.renameProgram("Safety checks");
    assert.equal(edited.refused, "badName");
    edited.renameProgram("Lamps");
    assert.equal(edited.project.programs[1]!.name, "Lamps");
    edited.selectProgram(0);
    assert.equal(edited.program, 0);
    edited.removeProgram();
    assert.deepEqual(edited.project.programs.map((program) => program.name), ["Lamps"]);
    edited.removeProgram();
    assert.equal(edited.project.programs.length, 1);
    edited.undo();
    assert.equal(edited.project.programs.length, 2);
  });

  test("programs change places, the selection staying with the one shown", () => {
    const { edited } = editor();
    edited.renameProgram("Faults");
    edited.addProgram();
    edited.addProgram();
    const names = () => edited.project.programs.map((program) => program.name);
    assert.deepEqual(names(), ["Faults", "Program2", "Program3"]);
    edited.select(0, ["logic"]);
    edited.moveProgram(-1);
    assert.deepEqual(names(), ["Faults", "Program3", "Program2"]);
    assert.equal(edited.program, 1);
    assert.deepEqual(edited.selection, { network: 0, path: ["logic"] });
    edited.moveProgram(-1);
    const before = edited.project;
    edited.moveProgram(-1); // already first
    assert.equal(edited.project, before);
    edited.undo();
    edited.undo();
    assert.deepEqual(names(), ["Faults", "Program2", "Program3"]);
    assert.equal(edited.program, 2);
    const last = edited.project;
    edited.moveProgram(1); // already last
    assert.equal(edited.project, last);
  });

  // The programs run from the first to the last: on a conflict, the later one wins.
  test("the order of the programs is the order they run in", {
    skip: !compilerFound && "g++ not found",
  }, () => {
    const { edited } = editor();
    variable(edited, "Out", { address: "%Q0" });
    const write = (kind: "set" | "reset") => {
      edited.select(0, ["outputs", 0]);
      edited.change({ kind, target: "Out" });
    };
    write("set");
    edited.addProgram();
    write("reset");
    const result = () => {
      const { binary, errors } = compile(edited.project, context);
      assert.deepEqual(errors, []);
      return binary!;
    };
    assert.equal(runOnEngine(result(), [{ expect: { Out: 0 } }]), null);
    edited.moveProgram(-1); // the reset now runs first
    assert.equal(runOnEngine(result(), [{ expect: { Out: 1 } }]), null);
  });

  test("a change that would pass a limit is dropped", () => {
    const { edited } = editor();
    edited.select(0, ["logic"]);
    edited.add("contact", "after");
    // Series and parallel in turn nest one level more each time.
    let refused = false;
    for (let i = 0; i < 80 && !refused; i++) {
      edited.add("contact", i % 2 === 0 ? "parallel" : "after");
      refused = edited.refused !== null;
    }
    assert.equal(edited.refused, "tooDeep");
    assert.deepEqual(checkShape(edited.project), []);
  });

  test("listeners hear of every change", () => {
    const { edited } = editor();
    let heard = 0;
    edited.listen(() => heard++);
    edited.select(0, ["logic"]);
    edited.add("contact", "after");
    edited.changeVariable(3, { name: "x" }); // no such variable
    assert.ok(heard >= 2);
  });

  test("random actions keep a project that can be held and compiled", () => {
    for (let round = 0; round < 60; round++) {
      const random = randomFrom(round + 101);
      const { edited } = editor();
      const words = ["a", "b", "%I0", "%Q0", "TON1.Q", "2x", "", "TON1"];
      const word = () => words[random(words.length)]!;
      for (let step = 0; step < 60; step++) {
        const node = edited.node();
        [
          () => edited.select(random(3), [["logic"], ["outputs", 0]][random(2)]!),
          () => edited.add("contact", ["before", "after", "parallel"][random(3)] as any),
          () => edited.add("block", "after", kStandardBlocks[random(9)]!.type),
          () => edited.add("compare", "parallel"),
          () => edited.addOutput(),
          () => edited.remove(),
          () => edited.deselect(),
          () => edited.addNetwork(),
          () => edited.removeNetwork(random(3)),
          () => edited.addVariable(),
          () => edited.changeVariable(random(3), { name: word() }),
          () => edited.changeVariable(random(3), { address: word() }),
          () => edited.removeVariable(random(3)),
          () => node?.kind === "contact" && edited.change({ ...node, operand: word() }),
          () => node?.kind === "block" && edited.change({ ...node, name: word() }),
          () => node?.kind === "coil" && edited.change({ ...node, target: word() }),
          () => edited.undo(),
          () => edited.redo(),
          () => edited.addProgram(),
          () => edited.removeProgram(),
        ][random(20)]!();
        const where = `round ${round}, step ${step}`;
        assert.deepEqual(checkShape(edited.project), [], where);
        assert.doesNotThrow(() => edited.errors(), where);
        const { selection } = edited;
        if (selection !== null) {
          const program = ladder(edited.project.programs[edited.program]!);
          const held = program.networks[selection.network]!;
          assert.ok(nodeAt(held, selection.path) !== undefined, where);
        }
      }
    }
  });
});

describe("draft", () => {
  test("none gives a new project", () => {
    assert.deepEqual(readDraft(null, "b"), { project: newProject("b"), unreadable: false });
  });

  test("a project being written is read back", () => {
    const project = newProject("b");
    assert.deepEqual(readDraft(JSON.stringify(project), "b"), { project, unreadable: false });
  });

  test("what cannot be held is told, never thrown", () => {
    const other = JSON.stringify(newProject("other"));
    for (const text of ["", "{", "null", "[]", "{}", other,
      JSON.stringify({ ...newProject("b"), format: 2 }),
      JSON.stringify({ ...newProject("b"), programs: [{ name: "P" }] }),
      // The editor tells programs apart by their names.
      JSON.stringify({
        ...newProject("b"),
        programs: [newProject("b").programs[0], { ...newProject("b").programs[0], name: "PROGRAM1" }],
      }),
    ]) {
      assert.deepEqual(readDraft(text, "b"), { project: newProject("b"), unreadable: true }, text);
    }
  });

  test("a project without a program gets one", () => {
    const empty = { ...newProject("b"), programs: [] };
    const { project, unreadable } = readDraft(JSON.stringify(empty), "b");
    assert.equal(unreadable, false);
    assert.equal(project.programs.length, 1);
  });
});

describe("limits of what a project may hold", () => {
  const long = "x".repeat(1001);
  const held = (change: (project: any) => void) => {
    const project = newProject("b") as any;
    project.programs[0].networks[0].logic = { kind: "block", type: "TON", name: "T", pins: {} };
    change(project);
    return checkShape(project).map((error) => error.code);
  };

  test("texts and pins are bounded", () => {
    assert.deepEqual(held(() => {}), []);
    assert.deepEqual(held((p) => (p.programs[0].networks[0].comment = long.slice(1))), []);
    for (const change of [
      (p: any) => (p.name = long),
      (p: any) => (p.programs[0].networks[0].comment = long),
      (p: any) => (p.variables = [{ name: "a", type: "BOOL", comment: long }]),
      (p: any) => (p.programs[0].networks[0].outputs[0].target = "a".repeat(101)),
      (p: any) => (p.programs[0].networks[0].logic.type = "T".repeat(48)),
      (p: any) => (p.programs[0].networks[0].logic.pins = { PT: "a".repeat(101) }),
      (p: any) =>
        (p.programs[0].networks[0].logic.pins = Object.fromEntries(
          Array.from({ length: 17 }, (_, i) => [`p${i}`, 1]),
        )),
      (p: any) => (p.programs[0].networks[0].logic.pins = { ["P".repeat(48)]: 1 }),
    ]) {
      assert.notDeepEqual(held(change), [], String(change));
    }
  });
});

describe("kept program", () => {
  function store(initial: Record<string, string> = {}) {
    const kept = new Map(Object.entries(initial));
    const keeper = {
      full: false,
      getItem: (key: string) => kept.get(key) ?? null,
      removeItem: (key: string) => void kept.delete(key),
      setItem(key: string, value: string) {
        if (this.full) throw new Error("full");
        kept.set(key, value);
      },
    };
    return { kept, keeper };
  }

  test("is kept for its board, and read back", () => {
    const { kept, keeper } = store();
    const draft = openDraft(() => keeper, "b");
    assert.equal(draft.warning(), null);
    draft.save({ ...draft.project, name: "Mine" });
    assert.deepEqual([...kept.keys()], ["plc.draft.b"]);
    assert.equal(openDraft(() => keeper, "b").project.name, "Mine");
    assert.equal(openDraft(() => keeper, "c").project.name, "Project");
  });

  // Programs were first kept by profile only.
  test("a program kept for the profile goes to the first board that asks", () => {
    const { kept, keeper } = store({
      "plc.draft.b": JSON.stringify({ ...newProject("b"), name: "Former" }),
    });
    assert.equal(openDraft(() => keeper, "b", "unit1").project.name, "Former");
    assert.deepEqual([...kept.keys()], ["plc.draft.b.unit1"]);
    assert.equal(openDraft(() => keeper, "b", "unit2").project.name, "Project");
  });

  test("what cannot be read is set apart before anything is written over it", () => {
    const { kept, keeper } = store({ "plc.draft.b": "{broken" });
    const draft = openDraft(() => keeper, "b");
    assert.equal(draft.warning(), "unreadable");
    draft.save(draft.project);
    assert.equal(kept.get("plc.draft.b.unreadable"), "{broken");
    assert.notEqual(kept.get("plc.draft.b"), "{broken");
  });

  test("a text set apart is never written over by another", () => {
    const { kept, keeper } = store({ "plc.draft.b": "{first" });
    openDraft(() => keeper, "b");
    openDraft(() => keeper, "b"); // the same again takes no other place
    keeper.setItem("plc.draft.b", "{second");
    openDraft(() => keeper, "b").save(newProject("b"));
    assert.equal(kept.get("plc.draft.b.unreadable"), "{first");
    assert.equal(kept.get("plc.draft.b.unreadable-2"), "{second");
    assert.equal(kept.size, 3);
  });

  test("what cannot be set apart is left where it is", () => {
    const { kept, keeper } = store({ "plc.draft.b": "{broken" });
    keeper.full = true;
    const draft = openDraft(() => keeper, "b");
    assert.equal(draft.warning(), "notKept");
    keeper.full = false;
    draft.save(draft.project);
    assert.equal(kept.get("plc.draft.b"), "{broken");
  });

  test("a browser that keeps nothing is said, and the page goes on", () => {
    const refused = openDraft(() => {
      throw new Error("turned off");
    }, "b");
    assert.equal(refused.warning(), "notKept");
    refused.save(refused.project);

    const { keeper } = store();
    const draft = openDraft(() => keeper, "b");
    keeper.full = true;
    draft.save(draft.project);
    assert.equal(draft.warning(), "notKept");
    keeper.full = false;
    draft.save(draft.project);
    assert.equal(draft.warning(), null);
  });
});
