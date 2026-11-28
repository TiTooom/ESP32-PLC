// The changes of the editor on a network.
import assert from "node:assert/strict";
import { describe, test } from "node:test";
import {
  addOutput,
  enclosing,
  extend,
  insert,
  nodeAt,
  parseOperand,
  pathOf,
  pathText,
  remove,
  replace,
} from "../src/ladder/edit.ts";
import type { Edit, Path, Selection } from "../src/ladder/edit.ts";
import type { Coil, Contact, Element, Network } from "../src/model/project.ts";
import { checkShape } from "../src/model/project_check.ts";
import { randomFrom, randomNetwork } from "./random.ts";

const contact = (operand: string): Contact => ({ kind: "contact", operand });
const wire = (): Element => ({ kind: "series", items: [] });
const series = (...items: Element[]): Element => ({ kind: "series", items });
const parallel = (...branches: Element[]): Element => ({ kind: "parallel", branches });
const network = (logic: Element = wire(), outputs?: Coil[]): Network => ({
  logic,
  outputs: outputs ?? [{ kind: "coil", target: "q" }],
});
const at = (...path: Path): Selection => ({ path });
const selected = (edit: Edit) => pathText(edit.selection!.path);

describe("insert", () => {
  test("on a wire, takes its place", () => {
    const a = contact("a");
    const edit = insert(network(), at("logic"), a, "after");
    assert.deepEqual(edit.network.logic, a);
    assert.equal(selected(edit), "logic");
  });

  test("before and after make a series, which stays flat", () => {
    let edit = insert(network(contact("b")), at("logic"), contact("c"), "after");
    edit = insert(edit.network, at("logic", "items", 0), contact("a"), "before");
    assert.deepEqual(edit.network.logic, series(contact("a"), contact("b"), contact("c")));
    assert.equal(selected(edit), "logic.items[0]");
    edit = insert(edit.network, at("logic", "items", 1), contact("x"), "after");
    assert.deepEqual(
      edit.network.logic,
      series(contact("a"), contact("b"), contact("x"), contact("c")),
    );
    assert.equal(selected(edit), "logic.items[2]");
  });

  test("in parallel makes branches, which stay flat", () => {
    let edit = insert(network(contact("a")), at("logic"), contact("b"), "parallel");
    assert.deepEqual(edit.network.logic, parallel(contact("a"), contact("b")));
    assert.equal(selected(edit), "logic.branches[1]");
    edit = insert(edit.network, at("logic", "branches", 0), contact("c"), "parallel");
    assert.deepEqual(
      edit.network.logic,
      parallel(contact("a"), contact("c"), contact("b")),
    );
  });

  // A wire beside an element would let the power through whatever the element says.
  test("in parallel on a wire, takes its place too", () => {
    let edit = insert(network(), at("logic"), contact("a"), "parallel");
    assert.deepEqual(edit.network.logic, contact("a"));
    const branch = network(parallel(wire(), contact("b")));
    edit = insert(branch, at("logic", "branches", 0), contact("a"), "parallel");
    assert.deepEqual(edit.network.logic, parallel(contact("a"), contact("b")));
  });

  test("in parallel on a coil without a condition, does nothing", () => {
    const before = network(contact("a"));
    const edit = insert(before, at("outputs", 0), contact("b"), "parallel");
    assert.equal(edit.network, before);
  });

  test("a range of a series goes in parallel as a whole", () => {
    const logic = series(contact("a"), contact("b"), contact("c"), contact("d"));
    const range = extend(network(logic), at("logic", "items", 2), ["logic", "items", 1]);
    assert.deepEqual(range, { path: ["logic", "items", 1], to: 2 });
    const edit = insert(network(logic), range, contact("x"), "parallel");
    assert.deepEqual(
      edit.network.logic,
      series(
        contact("a"),
        parallel(series(contact("b"), contact("c")), contact("x")),
        contact("d"),
      ),
    );
    assert.equal(selected(edit), "logic.items[1].branches[1]");
  });

  test("beside a range, before and after it", () => {
    const logic = series(contact("a"), contact("b"), contact("c"));
    const range: Selection = { path: ["logic", "items", 0], to: 1 };
    assert.deepEqual(
      insert(network(logic), range, contact("x"), "after").network.logic,
      series(contact("a"), contact("b"), contact("x"), contact("c")),
    );
  });

  test("on a coil, adds a condition of this output", () => {
    let edit = insert(network(), at("outputs", 0), contact("a"), "after");
    assert.deepEqual(edit.network.outputs[0]!.when, contact("a"));
    assert.equal(selected(edit), "outputs[0].when");
    edit = insert(edit.network, at("outputs", 0), contact("b"), "after");
    edit = insert(edit.network, at("outputs", 0), contact("z"), "before");
    assert.deepEqual(
      edit.network.outputs[0]!.when,
      series(contact("z"), contact("a"), contact("b")),
    );
    edit = insert(network(), at("outputs", 0), contact("a"), "after");
    edit = insert(edit.network, at("outputs", 0), contact("b"), "parallel");
    assert.deepEqual(edit.network.outputs[0]!.when, parallel(contact("a"), contact("b")));
  });

  test("a place that is not there changes nothing", () => {
    const before = network(contact("a"));
    for (const path of [["logic", "items", 3], ["outputs", 4], ["nothing"]]) {
      const edit = insert(before, { path }, contact("b"), "after");
      assert.equal(edit.network, before);
      assert.equal(edit.selection, null);
    }
  });

  test("leaves the former network as it was", () => {
    const before = network(series(contact("a"), contact("b")));
    const copy = structuredClone(before);
    insert(before, at("logic", "items", 0), contact("c"), "parallel");
    remove(before, at("logic", "items", 0));
    assert.deepEqual(before, copy);
  });
});

describe("remove", () => {
  test("from a series, which collapses around one item", () => {
    const edit = remove(network(series(contact("a"), contact("b"))), at("logic", "items", 0));
    assert.deepEqual(edit.network.logic, contact("b"));
    assert.equal(selected(edit), "logic");
  });

  test("a branch, until the parallel is gone", () => {
    const logic = series(contact("a"), parallel(contact("b"), contact("c")));
    const edit = remove(network(logic), at("logic", "items", 1, "branches", 1));
    assert.deepEqual(edit.network.logic, series(contact("a"), contact("b")));
    assert.equal(selected(edit), "logic.items[1]");
  });

  test("every item of a branch takes the branch away", () => {
    const logic = parallel(series(contact("a"), contact("b")), contact("c"));
    const range: Selection = { path: ["logic", "branches", 0, "items", 0], to: 1 };
    const edit = remove(network(logic), range);
    assert.deepEqual(edit.network.logic, contact("c"));
    assert.equal(selected(edit), "logic");
  });

  test("the last element leaves a wire", () => {
    const edit = remove(network(contact("a")), at("logic"));
    assert.deepEqual(edit.network.logic, wire());
    assert.equal(selected(edit), "logic");
  });

  test("a range", () => {
    const logic = series(contact("a"), contact("b"), contact("c"));
    const edit = remove(network(logic), { path: ["logic", "items", 0], to: 1 });
    assert.deepEqual(edit.network.logic, contact("c"));
  });

  test("a whole condition leaves its coil without one", () => {
    const coil: Coil = { kind: "set", target: "q", when: contact("a") };
    const edit = remove(network(wire(), [coil]), at("outputs", 0, "when"));
    assert.deepEqual(edit.network.outputs[0], { kind: "set", target: "q" });
    assert.equal(selected(edit), "outputs[0]");
  });

  test("an output, never the last one", () => {
    const two = network(wire(), [
      { kind: "coil", target: "a" },
      { kind: "coil", target: "b" },
    ]);
    const edit = remove(two, at("outputs", 1));
    assert.deepEqual(edit.network.outputs, [{ kind: "coil", target: "a" }]);
    assert.equal(selected(edit), "outputs[0]");
    const last = remove(edit.network, at("outputs", 0));
    assert.deepEqual(last.network.outputs, [{ kind: "coil", target: "" }]);
  });
});

describe("outputs, groups, replacement", () => {
  test("an output is added after the selected one", () => {
    let edit = addOutput(network(), null);
    assert.equal(edit.network.outputs.length, 2);
    assert.equal(selected(edit), "outputs[1]");
    edit = addOutput(edit.network, at("outputs", 0));
    assert.equal(selected(edit), "outputs[1]");
    assert.equal(edit.network.outputs[2]!.target, "");
  });

  test("the group around a place", () => {
    const logic = series(contact("a"), parallel(contact("b"), contact("c")));
    const n = network(logic, [{ kind: "coil", target: "q", when: contact("d") }]);
    const up = (...path: Path) => {
      const group = enclosing(n, at(...path));
      return group === null ? null : pathText(group.path);
    };
    assert.equal(up("logic", "items", 1, "branches", 0), "logic.items[1]");
    assert.equal(up("logic", "items", 1), "logic");
    assert.equal(up("logic"), null);
    assert.equal(up("outputs", 0, "when"), "outputs[0]");
    assert.equal(up("outputs", 0), null);
  });

  test("a range only within one series", () => {
    const n = network(series(contact("a"), parallel(contact("b"), contact("c"))));
    assert.deepEqual(extend(n, at("logic", "items", 0), ["logic", "items", 1, "branches", 0]), {
      path: ["logic", "items", 1, "branches", 0],
    });
    assert.deepEqual(extend(n, null, ["logic", "items", 0]), { path: ["logic", "items", 0] });
    // The same place again is that place alone.
    assert.deepEqual(extend(n, at("logic", "items", 0), ["logic", "items", 0]), {
      path: ["logic", "items", 0],
    });
  });

  test("a place is replaced", () => {
    const edit = replace(network(series(contact("a"), contact("b"))), ["logic", "items", 1], {
      kind: "contact",
      operand: "c",
      negated: true,
    });
    assert.equal(selected(edit), "logic.items[1]");
    assert.equal((nodeAt(edit.network, ["logic", "items", 1]) as Contact).operand, "c");
  });

  test("what is typed as an operand", () => {
    const cases: [string, unknown][] = [
      ["", undefined],
      ["  ", undefined],
      [" Start ", "Start"],
      ["%I0", "%I0"],
      ["T1.Q", "T1.Q"],
      ["true", true],
      ["FALSE", false],
      ["12", 12],
      ["-3", -3],
      ["2.5", 2.5],
      ["2,5", 2.5],
      ["1e3", 1000],
      ["1e999", "1e999"],
      ["0x10", "0x10"],
      ["Infinity", "Infinity"],
    ];
    for (const [typed, expected] of cases) assert.equal(parseOperand(typed), expected, typed);
  });
});

// What the editor holds after any change.
function wellFormed(element: Element, within: string | null): void {
  if (element.kind === "series") {
    assert.notEqual(element.items.length, 1, "a series of one");
    if (element.items.length > 0) assert.notEqual(within, "series", "series in series");
    else assert.notEqual(within, "series", "a wire in a series");
    element.items.forEach((item) => wellFormed(item, "series"));
  } else if (element.kind === "parallel") {
    assert.ok(element.branches.length >= 2, "a parallel of one");
    assert.notEqual(within, "parallel", "parallel in parallel");
    element.branches.forEach((branch) => wellFormed(branch, "parallel"));
  }
}

function places(network: Network): Path[] {
  const found: Path[] = [];
  const walk = (element: Element, path: Path) => {
    found.push(path);
    if (element.kind === "series") {
      element.items.forEach((item, i) => walk(item, [...path, "items", i]));
    } else if (element.kind === "parallel") {
      element.branches.forEach((branch, i) => walk(branch, [...path, "branches", i]));
    }
  };
  walk(network.logic, ["logic"]);
  network.outputs.forEach((output, i) => {
    found.push(["outputs", i]);
    if (output.when !== undefined) walk(output.when, ["outputs", i, "when"]);
  });
  return found;
}

// Whether each output has power, given what each leaf answers.
function powers(network: Network, value: (leaf: Element) => boolean): boolean[] {
  const truth = (element: Element): boolean =>
    element.kind === "series"
      ? element.items.every(truth)
      : element.kind === "parallel"
        ? element.branches.some(truth)
        : value(element);
  const power = truth(network.logic);
  return network.outputs.map((output) => power && (!output.when || truth(output.when)));
}

// A true contact added in line, or a false one added in parallel, changes nothing.
test("what is added beside an element does not change what the network does", () => {
  for (let round = 0; round < 1500; round++) {
    const random = randomFrom(round + 5000);
    const before = randomNetwork(random);
    const all = places(before);
    let selection: Selection = { path: all[random(all.length)]! };
    if (random(3) === 0) selection = extend(before, selection, all[random(all.length)]!);
    const side = (["before", "after", "parallel"] as const)[random(3)]!;
    const target = nodeAt(before, selection.path)!;
    // An element put on a wire takes its place.
    if (target.kind === "series" && target.items.length === 0) continue;
    const added = contact("added");
    const after = insert(before, selection, added, side).network;
    for (let turn = 0; turn < 24; turn++) {
      const answers = new Map<Element, boolean>();
      const value = (leaf: Element) => {
        if (leaf === added) return side !== "parallel";
        if (!answers.has(leaf)) answers.set(leaf, random(2) === 0);
        return answers.get(leaf)!;
      };
      const expected = powers(before, value);
      assert.deepEqual(powers(after, value), expected, `round ${round}, ${side}`);
    }
  }
});

const wireBranches = (element: Element): number =>
  element.kind === "series"
    ? element.items.reduce((sum, item) => sum + wireBranches(item), 0)
    : element.kind === "parallel"
      ? element.branches.reduce(
          (sum, b) => sum + Number(b.kind === "series" && b.items.length === 0) + wireBranches(b),
          0,
        )
      : 0;

const wiresOf = (network: Network) =>
  wireBranches(network.logic) +
  network.outputs.reduce((sum, o) => sum + (o.when ? wireBranches(o.when) : 0), 0);

test("random changes keep a network that can be read", () => {
  for (let round = 0; round < 400; round++) {
    const random = randomFrom(round + 1);
    let current = randomNetwork(random);
    for (let step = 0; step < 30; step++) {
      const all = places(current);
      let selection: Selection = { path: all[random(all.length)]! };
      if (random(4) === 0) selection = extend(current, selection, all[random(all.length)]!);
      const added = contact(`n${step}`);
      const edit = [
        () => insert(current, selection, added, "before"),
        () => insert(current, selection, added, "after"),
        () => insert(current, selection, added, "parallel"),
        () => remove(current, selection),
        () => addOutput(current, selection),
      ][random(5)]!();
      const wires = wiresOf(current);
      current = edit.network;
      const where = `round ${round}, step ${step}`;
      assert.ok(wiresOf(current) <= wires, `${where}: a wire in parallel`);
      wellFormed(current.logic, null);
      for (const output of current.outputs) {
        if (output.when === undefined) continue;
        wellFormed(output.when, null);
        assert.notDeepEqual(output.when, wire(), where);
      }
      assert.ok(current.outputs.length >= 1, where);
      if (edit.selection !== null) {
        const node = nodeAt(current, edit.selection.path);
        assert.ok(node !== undefined, where);
        assert.deepEqual(pathOf(current, node), edit.selection.path, where);
      }
      const project = {
        format: 1,
        name: "p",
        board: "b",
        variables: [],
        programs: [{ name: "Main", language: "ladder", networks: [current] }],
      };
      // Only the depth may be refused: the editor then drops the change.
      for (const error of checkShape(project)) assert.equal(error.code, "tooDeep", where);
    }
  }
});
