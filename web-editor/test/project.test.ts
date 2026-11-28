// The check of a project: what is accepted, and what is refused with its place.
import assert from "node:assert/strict";
import { test } from "node:test";

import { checkProject, parseProject } from "../src/model/project_check.ts";
import {
  kMaxDepth,
  kMaxErrors,
  kMaxNameBytes,
  kMaxVariables,
} from "../src/model/project.ts";
import { selfHold } from "./examples.ts";

// The codes of the errors of the example once changed.
function codes(change: (project: any) => void): string[] {
  const project: any = selfHold();
  change(project);
  return checkProject(project).errors.map((error) => error.code);
}

function refused(code: string, change: (project: any) => void): void {
  const found = codes(change);
  assert.ok(found.includes(code), `expected ${code}, got ${JSON.stringify(found)}`);
}

function accepted(change: (project: any) => void): void {
  assert.deepEqual(codes(change), []);
}

const logic = (project: any, network = 0) => project.programs[0].networks[network].logic;

test("the example is accepted", () => {
  const result = checkProject(selfHold());
  assert.deepEqual(result.errors, []);
  assert.equal(result.project?.name, "Self hold");
});

test("an empty project is accepted", () => {
  const result = checkProject({
    format: 1,
    name: "Empty",
    board: "b",
    variables: [],
    programs: [],
  });
  assert.deepEqual(result.errors, []);
});

test("a text that is not JSON is refused", () => {
  for (const text of ["", "{", "nonsense", "[1,]"]) {
    const result = parseProject(text);
    assert.equal(result.project, null);
    assert.deepEqual(result.errors.map((e) => e.code), ["notJson"]);
  }
  assert.deepEqual(parseProject(JSON.stringify(selfHold())).errors, []);
});

test("the root must be a project of the known format", () => {
  for (const value of [null, 1, "x", [], true]) {
    assert.deepEqual(checkProject(value).errors.map((e) => e.code), ["badShape"]);
  }
  refused("badFormat", (p) => (p.format = 2));
  refused("badFormat", (p) => delete p.format);
  refused("badShape", (p) => delete p.variables);
  refused("badShape", (p) => (p.programs = {}));
  refused("badShape", (p) => (p.name = 3));
  refused("badShape", (p) => (p.board = ""));
  refused("unknownKey", (p) => (p.extra = 1));
  refused("unknownKey", (p) => (p.variables[0].adress = "%I0"));
  refused("unknownKey", (p) => (logic(p).items[1].invert = true));
});

test("variable names are identifiers, unique whatever their case", () => {
  for (const name of ["", "1a", "a b", "a-b", "é", "a.b", "%I0", "TRUE", "false"]) {
    refused("badName", (p) => p.variables.push({ name, type: "BOOL" }));
  }
  refused("badName", (p) =>
    p.variables.push({ name: "a".repeat(kMaxNameBytes + 1), type: "BOOL" }),
  );
  accepted((p) => p.variables.push({ name: "a".repeat(kMaxNameBytes), type: "BOOL" }));
  accepted((p) => p.variables.push({ name: "_Pump_2", type: "BOOL" }));
  refused("duplicateName", (p) => p.variables.push({ name: "start", type: "BOOL" }));
  refused("duplicateName", (p) => p.variables.push({ name: "lampdelay", type: "BOOL" }));
});

test("types and addresses agree", () => {
  refused("badType", (p) => (p.variables[0].type = "STRING"));
  refused("badType", (p) => (p.variables[0].type = "bool"));
  for (const address of ["I0", "%I", "%I256", "%I01", "%IW64", "%M0", "%D0", "%X1", 3]) {
    refused("badAddress", (p) => (p.variables[0].address = address));
  }
  refused("badAddress", (p) => (p.variables[0].address = "%IW0"));
  refused("badAddress", (p) => p.variables.push({ name: "w", type: "BOOL", address: "%QW0" }));
  refused("badAddress", (p) => p.variables.push({ name: "w", type: "DINT", address: "%IW0" }));
  accepted((p) => {
    p.variables.push({ name: "w", type: "INT", address: "%IW63" });
    p.variables.push({ name: "v", type: "INT", address: "%QW0" });
  });
  refused("duplicateAddress", (p) =>
    p.variables.push({ name: "Again", type: "BOOL", address: "%I0" }),
  );
});

test("initial values, retained values and access", () => {
  const add = (variable: object) => (p: any) => p.variables.push({ name: "v", ...variable });
  accepted(add({ type: "BOOL", initial: true }));
  accepted(add({ type: "INT", initial: -32768 }));
  accepted(add({ type: "DINT", initial: 2147483647 }));
  accepted(add({ type: "REAL", initial: -1.5 }));
  accepted(add({ type: "TIME", initial: 0 }));
  for (const bad of [
    { type: "BOOL", initial: 1 },
    { type: "INT", initial: 32768 },
    { type: "INT", initial: 1.5 },
    { type: "DINT", initial: 2147483648 },
    { type: "REAL", initial: 1e39 },
    { type: "REAL", initial: "1" },
    { type: "TIME", initial: -1 },
    { type: "TIME", initial: 2147483648 },
  ]) {
    refused("badInitial", add(bad));
  }
  refused("badInitial", (p) => (p.variables[0].initial = true));
  accepted(add({ type: "DINT", retain: true, access: "readwrite", comment: "count" }));
  refused("badRetain", (p) => (p.variables[2].retain = true));
  refused("badShape", add({ type: "BOOL", retain: 1 }));
  refused("badAccess", add({ type: "BOOL", access: "write" }));
  refused("badAccess", (p) => (p.variables[0].access = "readwrite"));
});

test("the number of variables is bounded", () => {
  const many = (count: number) => (p: any) => {
    while (p.variables.length < count) {
      p.variables.push({ name: `v${p.variables.length}`, type: "BOOL" });
    }
  };
  accepted(many(kMaxVariables));
  refused("tooMany", many(kMaxVariables + 1));
});

test("programs", () => {
  refused("badName", (p) => (p.programs[0].name = "a b"));
  refused("duplicateName", (p) => p.programs.push({ ...p.programs[0], networks: [] }));
  refused("badLanguage", (p) => (p.programs[0].language = "grafcet"));
  refused("badShape", (p) => delete p.programs[0].networks);
  refused("badShape", (p) => delete p.programs[0].networks[0].logic);
  refused("badShape", (p) => (p.programs[0].networks[0].outputs = []));
});

test("the elements of a network", () => {
  refused("badElement", (p) => (logic(p).items[1] = { kind: "switch" }));
  refused("badShape", (p) => (logic(p).items = "none"));
  refused("badShape", (p) => (logic(p).items[0].branches = [logic(p).items[0].branches[0]]));
  refused("badShape", (p) => (logic(p).items[1].negated = "yes"));
  accepted((p) => (p.programs[0].networks[0].logic = { kind: "series", items: [] }));
  accepted((p) =>
    logic(p).items.push({ kind: "compare", op: ">=", left: "Elapsed", right: 1000 }),
  );
  refused("badElement", (p) =>
    logic(p).items.push({ kind: "compare", op: "==", left: "Elapsed", right: 1 }),
  );
  refused("badOperand", (p) =>
    logic(p).items.push({ kind: "compare", op: "=", left: "Elapsed", right: null }),
  );
});

test("operands name what exists", () => {
  accepted((p) => (logic(p).items[1].operand = "%I7"));
  accepted((p) => (logic(p).items[1].operand = "LampDelay.Q"));
  accepted((p) => (logic(p).items[1].operand = "stop")); // the case does not matter
  refused("unknownName", (p) => (logic(p).items[1].operand = "Missing"));
  refused("unknownName", (p) => (logic(p).items[1].operand = "Other.Q"));
  refused("badOperand", (p) => (logic(p).items[1].operand = "%M0"));
  refused("badOperand", (p) => (logic(p).items[1].operand = "%I999"));
  refused("badOperand", (p) => (logic(p).items[1].operand = "a.b.c"));
  refused("badOperand", (p) => (logic(p).items[1].operand = 1)); // a contact needs a name
});

test("coils write what may be written", () => {
  const coil = (target: unknown, kind = "coil") => (p: any) =>
    (p.programs[0].networks[0].outputs = [{ kind, target }]);
  for (const kind of ["coil", "set", "reset"]) accepted(coil("Motor", kind));
  accepted(coil("%Q3"));
  refused("notWritable", coil("Start"));
  refused("notWritable", coil("%I0"));
  refused("notWritable", coil("LampDelay.Q"));
  refused("notBoolean", coil("Delay"));
  refused("notBoolean", coil("%QW0"));
  refused("unknownName", coil("Missing"));
  refused("badElement", coil("Motor", "toggle"));
  accepted((p) => {
    p.programs[0].networks[0].outputs[0].negated = true;
    p.programs[0].networks[0].outputs[0].when = { kind: "contact", operand: "Start" };
  });
  refused("unknownKey", (p) => {
    p.programs[0].networks[0].outputs = [{ kind: "set", target: "Motor", negated: true }];
  });
});

test("contacts are boolean", () => {
  refused("notBoolean", (p) => (logic(p).items[1].operand = "Delay"));
  refused("notBoolean", (p) => (logic(p).items[1].operand = "%IW0"));
});

test("block instances", () => {
  const block = (project: any) => logic(project, 1).items[1];
  refused("badName", (p) => (block(p).name = "a b"));
  refused("duplicateName", (p) => (block(p).name = "Motor"));
  refused("duplicateName", (p) => logic(p).items.push({ ...block(p) }));
  refused("badShape", (p) => (block(p).type = ""));
  refused("badShape", (p) => (block(p).pins = []));
  refused("badOperand", (p) => (block(p).pins.PT = {}));
  refused("unknownName", (p) => (block(p).pins.PT = "Missing"));
  accepted((p) => (block(p).pins.PT = 500));
});

test("errors say where they are", () => {
  const project: any = selfHold();
  logic(project).items[0].branches[1].operand = "Missing";
  project.variables[1].type = "word";
  const errors = checkProject(project).errors;
  const located = errors.find((e) => e.code === "unknownName");
  assert.equal(located?.program, "Main");
  assert.equal(located?.network, 0);
  assert.equal(located?.at, "logic.items[0].branches[1].operand");
  assert.equal(located?.detail, "Missing");
  assert.equal(errors.find((e) => e.code === "badType")?.at, "variables[1].type");
  assert.equal(checkProject(project).project, null);
});

test("depth and errors are bounded", () => {
  const nested = (levels: number) => {
    let node: object = { kind: "contact", operand: "Start" };
    for (let i = 1; i < levels; i++) node = { kind: "series", items: [node] };
    return node;
  };
  accepted((p) => (p.programs[0].networks[0].logic = nested(kMaxDepth)));
  refused("tooDeep", (p) => (p.programs[0].networks[0].logic = nested(kMaxDepth + 1)));
  refused("tooDeep", (p) => (p.programs[0].networks[0].logic = nested(100000)));
  const project: any = selfHold();
  project.variables = Array.from({ length: 200 }, () => ({ name: "1", type: "?" }));
  assert.equal(checkProject(project).errors.length, kMaxErrors);
});

// A file made to trouble the one who describes what is wrong in it.
test("values that cannot be turned into text are refused, not thrown on", () => {
  let deep: unknown = [];
  for (let i = 0; i < 100000; i++) deep = [deep];
  for (const trap of [{ toString: 0 }, { toString: 1, valueOf: 2 }, deep]) {
    const places: ((p: any) => void)[] = [
      (p) => (p.variables[0].name = trap),
      (p) => (p.variables[0].type = trap),
      (p) => (p.variables[0].address = trap),
      (p) => (logic(p).items[1].kind = trap),
      (p) => (p.programs[0].networks[0].outputs[0].kind = trap),
      (p) => (p.programs[0].name = trap),
      (p) => (logic(p).items[1].operand = trap),
    ];
    for (const change of places) {
      assert.notDeepEqual(codes(change), []);
    }
  }
});

// JSON never makes them, an editor that deletes an entry could.
test("a list with a hole is refused", () => {
  const holes: ((p: any) => void)[] = [
    (p) => delete p.variables[1],
    (p) => delete p.programs[0],
    (p) => delete p.programs[0].networks[0],
    (p) => delete p.programs[0].networks[0].outputs[0],
    (p) => delete logic(p).items[0],
    (p) => delete logic(p).items[0].branches[0],
    (p) => logic(p).items.length++,
    (p) => (p.variables.length = 1e9),
  ];
  for (const change of holes) refused("badShape", change);
});

// It would let the power through whatever the other branches say.
test("an empty branch of a parallel is refused", () => {
  refused("emptyBranch", (p) => (logic(p).items[0].branches[1] = { kind: "series", items: [] }));
});

// Whatever comes from the board or a file is judged, never thrown on.
test("random damage never throws", () => {
  let seed = 0x1234567;
  const below = (limit: number) => {
    seed = (Math.imul(seed, 1103515245) + 12345) >>> 0;
    return (seed >>> 8) % limit;
  };
  const junk: unknown[] = [null, true, -1, 1.5, "", "x", "%I0", [], {}, [null], { kind: 1 }];
  for (let round = 0; round < 5000; round++) {
    const project: any = selfHold();
    for (let change = 0; change <= below(5); change++) {
      let node: any = project;
      let key: string | undefined;
      while (node !== null && typeof node === "object" && Object.keys(node).length > 0) {
        const keys = Object.keys(node);
        key = keys[below(keys.length)]!;
        if (below(3) === 0 || typeof node[key] !== "object" || node[key] === null) break;
        node = node[key];
      }
      if (key !== undefined && node !== null && typeof node === "object") {
        if (below(4) === 0) delete node[key];
        else node[key] = structuredClone(junk[below(junk.length)]);
      }
    }
    const result = checkProject(project);
    assert.equal(result.project === null, result.errors.length > 0, `round ${round}`);
  }
  assert.doesNotThrow(() => checkProject(JSON.parse('{"__proto__": 1, "constructor": 2}')));
  assert.ok(codes((p) => (logic(p).items[1].operand = "constructor")).includes("unknownName"));
  assert.ok(codes((p) => (logic(p).items[1].operand = "__proto__")).includes("unknownName"));
});
