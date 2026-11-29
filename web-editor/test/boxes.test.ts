// Code boxes compiled and run by the engine: their code, their kinds, and the way ladder
// networks and GRAFCET actions call them.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { compile } from "../src/compiler/compile.ts";
import type {
  Action,
  BoxKind,
  BoxPin,
  CodeBox,
  Element,
  Network,
  Operand,
  Program,
  Project,
  Variable,
  VariableType,
} from "../src/model/project.ts";
import { checkProject } from "../src/model/project_check.ts";
import { bit, first, grafcet, input, jump, output, step, when } from "./charts.ts";
import { compilerFound, runOnEngine } from "./engine.ts";
import type { Step as Scan } from "./engine.ts";
import { randomFrom } from "./random.ts";

const pin = (
  direction: BoxPin["direction"],
  type: VariableType,
  name: string,
  initial?: BoxPin["initial"],
): BoxPin => (initial === undefined ? { name, type, direction } : { name, type, direction, initial });
const box = (name: string, kind: BoxKind, pins: BoxPin[], code: string): CodeBox => ({
  name,
  kind,
  pins,
  code,
});
const value = (name: string, type: VariableType, initial?: number): Variable =>
  initial === undefined ? { name, type } : { name, type, initial };

const call = (type: string, name: string, pins: Record<string, Operand>): Element => ({
  kind: "block",
  type,
  name,
  pins,
});
const rung = (logic: Element, ...targets: string[]): Network => ({
  logic,
  outputs: (targets.length === 0 ? ["spare"] : targets).map((target) => ({
    kind: "coil",
    target,
  })),
});
const ladder = (...networks: Network[]): Program => ({
  name: "Main",
  language: "ladder",
  networks,
});
const wire: Element = { kind: "series", items: [] };

function project(boxes: CodeBox[], variables: Variable[], ...programs: Program[]): Project {
  return {
    format: 1,
    name: "Test",
    board: "board",
    variables: [...variables, bit("spare")],
    programs,
    boxes,
  };
}

function runs(source: Project, scans: Scan[]): void {
  const { binary, errors } = compile(source);
  assert.deepEqual(errors, []);
  assert.equal(runOnEngine(binary!, scans), null);
}

// A function box run once in a ladder network, its outputs written into variables of the
// same names with a "_" before.
function computes(
  code: string,
  inputs: [VariableType, string, number][],
  outputs: [VariableType, string][],
  expected: Record<string, number>,
): void {
  const pins = [
    ...inputs.map(([type, name]) => pin("in", type, name)),
    ...outputs.map(([type, name]) => pin("out", type, name)),
  ];
  const variables = [
    ...inputs.map(([type, name, initial]) =>
      type === "BOOL" ? bit(`_${name}`, { initial: initial !== 0 }) : value(`_${name}`, type, initial),
    ),
    ...outputs.map(([type, name]) => value(`_${name}`, type)),
  ];
  const wired = Object.fromEntries(
    [...inputs, ...outputs].map(([, name]) => [name, `_${name}`]),
  );
  // A boolean input takes the power; it is named so only when it comes after the first.
  const firstBool = inputs.find(([type]) => type === "BOOL")?.[1];
  const firstOut = outputs.find(([type]) => type === "BOOL")?.[1];
  const power: Element = firstBool === undefined ? wire : { kind: "contact", operand: `_${firstBool}` };
  if (firstBool !== undefined) delete wired[firstBool];
  const source = project(
    [box("F", "function", pins, code)],
    variables,
    ladder({
      logic: { kind: "series", items: [power, call("F", "f", wired)] },
      outputs: [{ kind: "coil", target: firstOut === undefined ? "spare" : `_${firstOut}` }],
    }),
  );
  runs(source, [
    {
      expect: Object.fromEntries(
        Object.entries(expected).map(([name, result]) => [`_${name}`, result]),
      ),
    },
  ]);
}

const failures = (source: Project) => {
  const result = compile(source);
  assert.equal(result.binary, null);
  return result.errors.map((e) =>
    e.box === undefined ? `${e.code} ${e.at}` : `${e.code} ${e.box} ${e.line}:${e.column}`,
  );
};

describe("the code of a box on the engine", { skip: !compilerFound }, () => {
  test("whole numbers: operations, clamp and wrap", () => {
    computes(
      `sum = a + b; diff = a - b; product = a * b; quotient = a / b; rest = a % b;
       narrow = a * 10000; wide = (dint) a * 1000000; negative = -a;`,
      [["INT", "a", -17], ["INT", "b", 5]],
      [
        ["DINT", "sum"], ["DINT", "diff"], ["DINT", "product"], ["DINT", "quotient"],
        ["DINT", "rest"], ["INT", "narrow"], ["DINT", "wide"], ["INT", "negative"],
      ],
      {
        sum: -12, diff: -22, product: -85, quotient: -3, rest: -2, narrow: -32768,
        wide: -17000000, negative: 17,
      },
    );
    computes(
      "big = a + 2147483647; low = -2147483647 - 1;",
      [["DINT", "a", 1]],
      [["DINT", "big"], ["DINT", "low"]],
      { big: -2147483648, low: -2147483648 },
    );
  });

  test("REAL numbers, mixed with whole ones, and casts", () => {
    computes(
      `r = a / 2.0 + n; half = (int) (a / 2.0); down = (dint) -2.5; up = (dint) 2.5;
       q = (real) n / 4; some = (bool) a; none = (bool) (a - a); big = (int) 100000.0;
       m = n / 4;`,
      [["REAL", "a", 7], ["INT", "n", 3]],
      [
        ["REAL", "r"], ["INT", "half"], ["DINT", "down"], ["DINT", "up"], ["REAL", "q"],
        ["BOOL", "some"], ["BOOL", "none"], ["INT", "big"], ["REAL", "m"],
      ],
      { r: 6.5, half: 4, down: -3, up: 3, q: 0.75, some: 1, none: 0, big: 32767, m: 0 },
    );
  });

  test("times", () => {
    computes(
      `u = t + 500ms; v = t * 3; w = t / 2; late = t > 1s; x = (time) ((dint) t - 5000);
       y = t < 2000;`,
      [["TIME", "t", 1500]],
      [["TIME", "u"], ["TIME", "v"], ["TIME", "w"], ["BOOL", "late"], ["TIME", "x"], ["BOOL", "y"]],
      { u: 2000, v: 4500, w: 750, late: 1, x: -3500, y: 1 },
    );
  });

  test("comparisons, logic, choice and built-in functions", () => {
    computes(
      `a1 = n > 2 && n <= 7; a2 = n == 8 || n != 7; a3 = !(n >= 8); pick = n > 5 ? 10 : 20;
       lo = min(n, 3); hi = max(n, 30); in = limit(0, n, 5); size = abs(-n);
       r = limit(0.5, n, 6.5); mix = n > 0 ? 1.5 : 2;`,
      [["INT", "n", 7]],
      [
        ["BOOL", "a1"], ["BOOL", "a2"], ["BOOL", "a3"], ["INT", "pick"], ["INT", "lo"],
        ["INT", "hi"], ["INT", "in"], ["INT", "size"], ["REAL", "r"], ["REAL", "mix"],
      ],
      { a1: 1, a2: 0, a3: 1, pick: 10, lo: 3, hi: 30, in: 5, size: 7, r: 6.5, mix: 1.5 },
    );
  });

  test("only what decides is worked out, so that a guard guards", () => {
    computes(
      `safe = d != 0 && 10 / d > 1; also = d == 0 || 10 / d > 1;
       q = d != 0 ? 10 / d : -1; if (d != 0) q = 10 / d;`,
      [["INT", "d", 0]],
      [["BOOL", "safe"], ["BOOL", "also"], ["INT", "q"]],
      { safe: 0, also: 1, q: -1 },
    );
  });

  test("conditions and loops", () => {
    computes(
      `dint total = 0;
       for (int i = 1; i <= 10; i++) total += i;
       sum = total;
       for (int i = 10; i > 0; i -= 3) { int twice = i * 2; down += twice; }
       for (int i = 0; i < 4; ++i) for (int j = 0; j < i; j++) pairs++;
       for (int i = 5; i < 5; i++) pairs = 100;
       if (n > 3) { if (n > 5) k = 2; else k = 1; } else { k = 0; }
       for (int i = 0; i < 4; i++) if (i > 0) inverse += 12 / i;`,
      [["INT", "n", 4]],
      [["DINT", "sum"], ["DINT", "down"], ["INT", "pairs"], ["INT", "k"], ["INT", "inverse"]],
      { sum: 55, down: 44, pairs: 6, k: 1, inverse: 22 },
    );
  });

  test("a division by zero of the run stops the board", () => {
    const source = project(
      [box("F", "function", [pin("in", "INT", "d"), pin("out", "INT", "q")], "q = 10 / d;")],
      [value("d", "INT"), value("q", "INT")],
      ladder(rung(call("F", "f", { d: "d", q: "q" }))),
    );
    runs(source, [{ state: "FAULT" }]);
  });

  test("a function starts from nothing, a block keeps its values", () => {
    const counting = (name: string, kind: BoxKind) =>
      box(
        name,
        kind,
        [
          pin("in", "BOOL", "add"),
          pin("out", "INT", "count"),
          pin("out", "BOOL", "many"),
          ...(kind === "block" ? [pin("memory", "INT", "kept", 40)] : []),
        ],
        `if (add) { count++; ${kind === "block" ? "kept++;" : ""} } many = count > 1;`,
      );
    const source = project(
      [counting("Fresh", "function"), counting("Keeping", "block")],
      [input("go", 0), value("f", "INT"), value("b", "INT"), output("lamp", 0)],
      ladder(
        rung({
          kind: "series",
          items: [{ kind: "contact", operand: "go" }, call("Fresh", "x", { count: "f" })],
        }),
        {
          logic: {
            kind: "series",
            items: [{ kind: "contact", operand: "go" }, call("Keeping", "y", { count: "b" })],
          },
          outputs: [{ kind: "coil", target: "lamp" }],
        },
      ),
    );
    runs(source, [
      { set: { "%I0": 1 }, expect: { f: 1, b: 1, lamp: 0 } },
      { expect: { f: 1, b: 2, lamp: 1 } },
      { set: { "%I0": 0 }, expect: { f: 0, b: 2, lamp: 1 } },
      { set: { "%I0": 1 }, expect: { f: 1, b: 3 } },
    ]);
  });

  test("each instance has its own memory, read by its outputs", () => {
    const source = project(
      [
        box(
          "Step",
          "block",
          [pin("out", "INT", "n"), pin("memory", "INT", "m", 5)],
          "m++; n = m;",
        ),
      ],
      [value("a", "INT"), value("b", "INT"), bit("flag")],
      ladder(
        rung(call("Step", "first", { n: "a" })),
        rung(call("Step", "second", {})),
        { logic: { kind: "compare", op: ">", left: "second.n", right: 6 }, outputs: [{ kind: "coil", target: "flag" }] },
        rung(call("Step", "third", { n: "b" })),
      ),
    );
    runs(source, [
      { expect: { a: 6, b: 6, flag: 0 } },
      { expect: { a: 7, b: 7, flag: 1 } },
    ]);
  });

  test("an action runs while it has power, which goes through it", () => {
    const source = project(
      [box("Add", "action", [pin("in", "INT", "by"), pin("out", "INT", "total")], "total += by;")],
      [input("go", 0), value("sum", "INT"), output("lamp", 0)],
      ladder({
        logic: {
          kind: "series",
          items: [{ kind: "contact", operand: "go" }, call("Add", "adder", { by: 3, total: "sum" })],
        },
        outputs: [{ kind: "coil", target: "lamp" }],
      }),
    );
    runs(source, [
      { expect: { sum: 0, lamp: 0 } },
      { set: { "%I0": 1 }, expect: { sum: 3, lamp: 1 } },
      { expect: { sum: 6, lamp: 1 } },
      { set: { "%I0": 0 }, expect: { sum: 6, lamp: 0 } },
      { set: { "%I0": 1 }, expect: { sum: 9 } },
    ]);
  });

  test("the power goes into the first boolean input and out of the first boolean output", () => {
    const source = project(
      [
        box("Not", "function", [pin("in", "BOOL", "a"), pin("out", "BOOL", "q")], "q = !a;"),
        box("Pass", "function", [pin("out", "INT", "one")], "one = 1;"),
      ],
      [input("go", 0), output("inverse", 0), output("same", 1), value("one", "INT")],
      ladder(
        rung({ kind: "series", items: [{ kind: "contact", operand: "go" }, call("Not", "n", {})] }, "inverse"),
        rung({ kind: "series", items: [{ kind: "contact", operand: "go" }, call("Pass", "p", { one: "one" })] }, "same"),
      ),
    );
    runs(source, [
      { expect: { inverse: 1, same: 0, one: 1 } },
      { set: { "%I0": 1 }, expect: { inverse: 0, same: 1 } },
    ]);
  });

  test("steps of a chart run boxes while active, or once", () => {
    const add = box("Add", "block", [pin("in", "INT", "by"), pin("out", "INT", "total")], "total += by;");
    const calls = (name: string, by: number, target: string, on?: "activation" | "deactivation"): Action => ({
      kind: "call",
      type: "Add",
      name,
      pins: { by, total: target },
      ...(on === undefined ? {} : { on }),
    });
    const source = project(
      [add],
      [input("a", 0), value("held", "INT"), value("entered", "INT"), value("left", "INT")],
      grafcet(
        "Cycle",
        first(0),
        when("a"),
        step(1, calls("w", 1, "held"), calls("e", 10, "entered", "activation"), calls("l", 100, "left", "deactivation")),
        when("NOT a"),
        jump(0),
      ),
    );
    runs(source, [
      { expect: { held: 0, entered: 0, left: 0 } },
      { set: { "%I0": 1 }, expect: { held: 1, entered: 10, left: 0 } },
      { expect: { held: 2, entered: 10, left: 0 } },
      { set: { "%I0": 0 }, expect: { held: 2, entered: 10, left: 100 } },
      { expect: { held: 2, entered: 10, left: 100 } },
      { set: { "%I0": 1 }, expect: { held: 3, entered: 20, left: 100 } },
    ]);
  });
});

test("random expressions give on the engine what they say", { skip: !compilerFound }, () => {
  const random = randomFrom(57);
  const inputs: [VariableType, string, number][] = [
    ["INT", "a", 1234], ["INT", "b", -7], ["DINT", "c", 100000], ["DINT", "d", 3],
  ];
  const values: Record<string, number> = { a: 1234, b: -7, c: 100000, d: 3 };
  // A whole expression with the value it has on 32 bits.
  const whole = (depth: number): [string, number] => {
    if (depth > 3 || random(4) === 0) {
      if (random(3) === 0) {
        const n = random(2000) - 1000;
        return n < 0 ? [`(${n})`, n] : [String(n), n];
      }
      const [, name] = inputs[random(4)]!;
      return [name, values[name]!];
    }
    const [x, a] = whole(depth + 1);
    const [y, b] = whole(depth + 1);
    switch (random(8)) {
      case 0:
        return [`(${x} + ${y})`, (a + b) | 0];
      case 1:
        return [`(${x} - ${y})`, (a - b) | 0];
      case 2:
        return [`(${x} * ${y})`, Math.imul(a, b)];
      case 3:
        return [`(${y} != 0 ? ${x} / ${y} : ${x})`, b === 0 ? a : Math.trunc(a / b) | 0];
      case 4:
        return [`(${y} != 0 ? ${x} % ${y} : ${y})`, b === 0 ? b : (a % b) | 0];
      case 5:
        return [`min(${x}, ${y})`, Math.min(a, b)];
      case 6:
        return [`max(${x}, ${y})`, Math.max(a, b)];
      default: {
        const [condition, holds] = truth(depth + 1);
        return [`(${condition} ? ${x} : ${y})`, holds ? a : b];
      }
    }
  };
  const truth = (depth: number): [string, boolean] => {
    if (depth > 3 || random(3) === 0) {
      const [x, a] = whole(depth + 1);
      const [y, b] = whole(depth + 1);
      return random(2) ? [`${x} < ${y}`, a < b] : [`${x} >= ${y}`, a >= b];
    }
    const [x, a] = truth(depth + 1);
    const [y, b] = truth(depth + 1);
    switch (random(3)) {
      case 0:
        return [`(${x} && ${y})`, a && b];
      case 1:
        return [`(${x} || ${y})`, a || b];
      default:
        return [`!(${x})`, !a];
    }
  };
  for (let round = 0; round < 40; round++) {
    const wanted: Record<string, number> = {};
    const lines: string[] = [];
    const outputs: [VariableType, string][] = [];
    for (let i = 0; i < 4; i++) {
      const [text, result] = whole(0);
      if (text.length > 700) continue;
      lines.push(`o${i} = ${text};`);
      outputs.push(["DINT", `o${i}`]);
      wanted[`o${i}`] = result;
    }
    const code = lines.join("\n");
    if (code.length > 3900) continue;
    computes(code, inputs, outputs, wanted);
  }
});

describe("what is refused in a box", () => {
  const one = (code: string, pins: BoxPin[] = []) =>
    project(
      [box("F", "function", [pin("in", "INT", "n"), pin("out", "INT", "q"), ...pins], code)],
      [value("v", "INT")],
      ladder(rung(call("F", "f", { n: 1, q: "v" }))),
    );

  test("names and types, where they are", () => {
    const refused = (code: string, ...expected: string[]) =>
      assert.deepEqual(failures(one(code)), expected, code);
    refused("q = missing;", "unknownName F 1:5");
    refused("missing = 1;", "unknownName F 1:1");
    refused("q = v;", "unknownName F 1:5");
    refused("n = 1;", "notWritable F 1:1");
    refused("\n\n  q = true;", "typeMismatch F 3:3");
    refused("q = n + 1.5;", "typeMismatch F 1:1");
    refused("dint d = n; q = d;", "typeMismatch F 1:13");
    refused("if (n) q = 1;", "notBoolean F 1:5");
    refused("q = n && true;", "typeMismatch F 1:5");
    refused("int n = 1;", "duplicateName F 1:1");
    refused("{ int k = 1; } q = k;", "unknownName F 1:20");
    refused("q = 40000;", "typeMismatch F 1:1");
    refused("time t = -1;", "typeMismatch F 1:1");
    refused("q = abs(1, 2);", "badCall F 1:5");
    refused("q = sqrt(4);", "unknownName F 1:5");
    refused("real r = 1.5 % 2;", "typeMismatch F 1:10");
  });

  test("what would not end, or would fault for sure", () => {
    const refused = (code: string, ...expected: string[]) =>
      assert.deepEqual(failures(one(code)), expected, code);
    refused("q = n / 0;", "divisionByZero F 1:5");
    refused("q = n % (2 - 2);", "divisionByZero F 1:5");
    refused("q /= 0;", "divisionByZero F 1:1");
    refused("for (int i = 0; i < n; i++) ;", "badLoop F 1:21");
    refused("for (int i = 0; i < 10; i--) ;", "badLoop F 1:1");
    refused("for (int i = 0; i < 10; i += 0) ;", "badLoop F 1:1");
    refused("for (int i = 0; i < 2000; i++) ;", "badLoop F 1:1");
    refused("for (int i = 32000; i <= 32767; i++) ;", "badLoop F 1:1");
    refused("for (int i = 0; i < 3; i++) i = 0;", "notWritable F 1:29");
    // A body that never runs is judged all the same.
    refused("for (int i = 0; i < 0; i++) q = true;", "typeMismatch F 1:29");
    refused("while (true) ;", "notSupported F 1:1");
  });

  test("loops that write nothing end the compilation all the same", { timeout: 5000 }, () => {
    const nest = (body: string, outer = "") =>
      `${outer}for (int i = 0; i < 1000; i++) for (int j = 0; j < 1000; j++)
       for (int k = 0; k < 1000; k++) ${body}`;
    const never = "for (int z = 0; z < 0; z++) ";
    for (const code of [nest(";"), nest("{ }"), nest("oops = 1;")]) {
      const found = failures(one(code));
      assert.ok(found.some((text) => text.startsWith("tooLarge F")), found.join());
    }
    // A body never run is judged once, not turn by turn.
    assert.deepEqual(compile(one(nest("q = n;", never))).errors, []);
    assert.deepEqual(failures(one(nest("oops = 1;", never))).length, 1);
    // The same in a box that nothing uses.
    const unused = project([box("F", "block", [], nest(";"))], [], ladder());
    assert.deepEqual(compile(unused).errors, []);
  });

  test("a loop refused still has its body judged", () => {
    assert.deepEqual(failures(one("for (int i = 0; i < n; i++) q = true;")), [
      "badLoop F 1:21",
      "typeMismatch F 1:29",
    ]);
    assert.deepEqual(failures(one("for (int i = 0; i < 2000; i++) oops = 1;")), [
      "badLoop F 1:1",
      "unknownName F 1:32",
    ]);
  });

  test("a constant that no whole number holds is not cast", () => {
    for (const code of ["q = (int) 10000000000.0;", "dint d = (dint) 2147483647.0;"]) {
      assert.equal(failures(one(code))[0]!.split(" ")[0], "typeMismatch", code);
    }
    assert.deepEqual(compile(one("q = (int) 40000.0; q = (int) -2.5;")).errors, []);
  });

  test("an expression too deep is refused where it is", () => {
    const deep = `${"n + (".repeat(31)}n${")".repeat(31)}`;
    // Said where it is in the box, and where the box is called.
    assert.deepEqual(failures(one(`q = 1;\nq = ${deep};`)), [
      "tooComplex logic",
      "tooComplex F 2:1",
    ]);
  });

  test("words of the language are no names, whatever their case", () => {
    assert.deepEqual(failures(one("int TRUE = 5;")), ["badSyntax F 1:5"]);
    assert.deepEqual(failures(one("int While;")), ["notSupported F 1:5"]);
    assert.deepEqual(failures(one("q = Abs;")), ["badSyntax F 1:5"]);
  });

  test("a program too long, said once in the box and once where it is called", () => {
    const code = "for (int i = 0; i < 900; i++) { q += n; q += n; }";
    assert.deepEqual(failures(one(code)), ["tooLarge logic", "tooLarge F 1:33"]);
  });

  test("the code is judged while the rest of the project is unfinished", () => {
    const source = project(
      [box("F", "function", [], "oops;")],
      [],
      ladder(rung({ kind: "contact", operand: "" })),
    );
    assert.deepEqual(failures(source), [
      "badOperand logic.operand",
      "badSyntax F 1:5",
    ]);
  });

  test("the code of a box that no program uses", () => {
    const source = project([box("F", "function", [], "oops;")], [], ladder());
    assert.deepEqual(failures(source), ["badSyntax F 1:5"]);
    const unused = project(
      [box("F", "block", [pin("memory", "INT", "m")], "m = m + 1;")],
      [],
      ladder(),
    );
    assert.deepEqual(compile(unused).errors, []);
  });

  test("calls that do not fit the box", () => {
    const add = box("Add", "function", [pin("in", "INT", "n"), pin("out", "INT", "q")], "q = n;");
    const source = (pins: Record<string, Operand>, type = "Add") =>
      project([add], [value("v", "INT"), bit("b")], ladder(rung(call(type, "f", pins))));
    assert.deepEqual(failures(source({})), ["missingPin logic.pins"]);
    assert.deepEqual(failures(source({ n: "b" })), ["typeMismatch logic.pins.n"]);
    assert.deepEqual(failures(source({ n: 1, z: 1 })), ["unknownPin logic.pins.z"]);
    assert.deepEqual(failures(source({ n: 1 }, "Other")), ["unknownBlock logic.type"]);
    const chart = (action: Action) =>
      project([add], [value("v", "INT")], grafcet("A", first(0, action)));
    const calling = (pins: Record<string, Operand>, type = "Add"): Action => ({
      kind: "call", type, name: "f", pins,
    });
    assert.deepEqual(failures(chart(calling({}))), ["missingPin chart[0].actions[0].pins"]);
    assert.deepEqual(failures(chart(calling({ n: 1, q: "missing" }))), [
      "unknownName chart[0].actions[0].pins.q",
    ]);
    assert.deepEqual(failures(chart(calling({ n: 1 }, "TON"))), [
      "unknownBlock chart[0].actions[0].type",
    ]);
  });

  test("the form of the boxes", () => {
    const codes = (boxes: unknown) =>
      checkProject({ ...project([], [], ladder()), boxes }).errors.map((e) => e.code);
    const good = box("F", "function", [pin("in", "INT", "a")], "");
    assert.deepEqual(codes([good]), []);
    assert.deepEqual(codes([{ ...good, name: "ton" }]), ["duplicateName"]);
    assert.deepEqual(codes([good, { ...good, name: "f" }]), ["duplicateName"]);
    assert.deepEqual(codes([{ ...good, name: "1a" }]), ["badName"]);
    assert.deepEqual(codes([{ ...good, kind: "macro" }]), ["badElement"]);
    assert.deepEqual(codes([{ ...good, code: 3 }]), ["badShape"]);
    assert.deepEqual(codes([{ ...good, code: " ".repeat(4001) }]), ["tooMany"]);
    assert.deepEqual(codes([{ ...good, extra: 1 }]), ["unknownKey"]);
    const pins = (...held: unknown[]) => codes([{ ...good, pins: held }]);
    assert.deepEqual(pins(pin("in", "INT", "if")), ["badName"]);
    assert.deepEqual(pins(pin("in", "INT", "While")), ["badName"]);
    assert.deepEqual(pins(pin("in", "INT", "a"), pin("out", "INT", "A")), ["duplicateName"]);
    assert.deepEqual(pins({ name: "a", type: "STRING", direction: "in" }), ["badType"]);
    assert.deepEqual(pins({ name: "a", type: "INT", direction: "both" }), ["badElement"]);
    assert.deepEqual(pins(pin("memory", "INT", "m")), ["badElement"]); // a function
    assert.deepEqual(pins(pin("in", "INT", "a", 3)), ["badInitial"]);
    const kept = { ...good, kind: "block", pins: [pin("memory", "BOOL", "a", 3)] };
    assert.deepEqual(codes([kept]), ["badInitial"]);
    const many = Array.from({ length: 17 }, (_, i) => pin("in", "BOOL", `p${i}`));
    assert.deepEqual(pins(...many), ["tooMany"]);
    for (const value of [null, 1, "a", {}, [null], [{ pins: null }]]) {
      assert.doesNotThrow(() => codes(value));
      assert.notDeepEqual(codes(value), []);
    }
  });
});
