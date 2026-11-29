// Loops decided while the program runs: while, do and for, their limit, and what the
// simulator makes of them.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { compile } from "../src/compiler/compile.ts";
import { newProject } from "../src/ladder/draft.ts";
import { Editor } from "../src/ladder/editor.ts";
import { kStandardBlocks } from "../src/compiler/catalog.ts";
import type { CodeBox, Project, VariableType } from "../src/model/project.ts";
import { checkProject } from "../src/model/project_check.ts";
import { Simulation } from "../src/sim/simulation.ts";
import {
  box,
  call,
  compiles,
  computes,
  failures,
  ladder,
  one,
  pin,
  project,
  rung,
  runs,
  value,
} from "./boxed.ts";
import { compilerFound, runOnEngine } from "./engine.ts";
import { randomFrom } from "./random.ts";

describe("loops on the engine", { skip: !compilerFound }, () => {
  test("while and do", () => {
    computes(
      `int i = 0;
       while (i < n) { i++; sum += i; }
       int j = 0;
       do j++; while (j < n);
       turns = j;
       do once++; while (false);
       while (false) never++;`,
      [["INT", "n", 10]],
      [["INT", "sum"], ["INT", "turns"], ["INT", "once"], ["INT", "never"]],
      { sum: 55, turns: 10, once: 1, never: 0 },
    );
  });

  test("for loops decided by values, in all their forms", () => {
    computes(
      `for (int i = 0; i < n; i++) sum += i;
       int k = 0;
       for (;;) { k++; if (k >= n) break; }
       last = k;
       for (int i = 0, j = n; i < j; i++) { j--; pairs++; }
       for (int i = 0; i < 10; i++) { i += 1; skipped++; }
       for (k = n; k > 0; k = k / 2) halves++;`,
      [["INT", "n", 10]],
      [["INT", "sum"], ["INT", "last"], ["INT", "pairs"], ["INT", "skipped"], ["INT", "halves"]],
      { sum: 45, last: 10, pairs: 5, skipped: 5, halves: 4 },
      // The board refuses a program whose loops could take too long.
      20,
    );
  });

  test("continue goes to the step of a for, and to the condition of a while and a do", () => {
    computes(
      `for (int i = 0; i < n; i++) { if (i % 2 == 0) continue; odd++; }
       int j = 0;
       while (j < n) { j++; if (j < 3) continue; late++; }
       int k = 0;
       do { k++; if (k < 3) continue; done++; } while (k < 5);`,
      [["INT", "n", 10]],
      [["INT", "odd"], ["INT", "late"], ["INT", "done"]],
      { odd: 5, late: 8, done: 3 },
    );
  });

  test("break, and what no run reaches", () => {
    computes(
      `while (true) { a++; if (a == 3) break; }
       do { b++; break; b = 100; } while (true);
       for (;;) { c++; break; }
       while (n > 0) { d++; break; d = 100; }
       do { e++; continue; e = 100; } while (e < 4);
       for (int i = 0; i < n; i++) { break; f = 100; }
       g = 1;`,
      [["INT", "n", 5]],
      [["INT", "a"], ["INT", "b"], ["INT", "c"], ["INT", "d"], ["INT", "e"], ["INT", "f"], ["INT", "g"]],
      { a: 3, b: 1, c: 1, d: 1, e: 4, f: 0, g: 1 },
    );
  });

  test("loops in loops, and switch in them", () => {
    computes(
      `int i = 0;
       while (i < n) {
         int j = 0;
         while (j < i) {
           switch (j % 3) {
             case 0: a++; break;
             case 1: j++; continue;
             default: b++; break;
           }
           j++;
         }
         i++;
       }`,
      [["INT", "n", 6]],
      [["INT", "a"], ["INT", "b"]],
      { a: 7, b: 3 },
      20,
    );
  });

  // The test of a do that its body always leaves is never reached: nothing of it is in
  // the program.
  test("a do left by its body, whatever its test", () => {
    const tests = ["n > 0", "n > 0 && n < 9", "n > 0 || n < 9", "n > 0 ? true : false"];
    for (const decided of tests) {
      computes(
        `do { break; } while (${decided});
         do break; while (${decided});
         do { a++; break; } while (${decided});
         if (n > 0) do { b++; break; } while (${decided}); else b = 9;
         switch (n) { case 1: do { c++; break; } while (${decided}); c++; break; }
         for (int i = 0; i < 3; i++) do { d++; break; } while (${decided});
         while (e < 2) { do { break; } while (${decided}); e++; }
         do { do { f++; break; } while (${decided}); break; } while (${decided});`,
        [["INT", "n", 1]],
        [["INT", "q"], ["INT", "a"], ["INT", "b"], ["INT", "c"], ["INT", "d"], ["INT", "e"], ["INT", "f"]],
        { q: 0, a: 1, b: 1, c: 2, d: 3, e: 2, f: 1 },
        10,
      );
    }
  });

  // A box whose loop turns as many times as its input says.
  const turning = (n: number, loopLimit?: number): Project => {
    const held: CodeBox = box(
      "Turn",
      "function",
      [pin("in", "DINT", "n"), pin("out", "DINT", "done")],
      "while (done < n) done++;",
    );
    if (loopLimit !== undefined) held.loopLimit = loopLimit;
    return project(
      [held],
      [value("n", "DINT", n), value("done", "DINT")],
      ladder(rung(call("Turn", "t", { n: "n", done: "done" }))),
    );
  };

  test("a loop past its limit stops the board", () => {
    runs(turning(100), [{ expect: { done: 100 } }, { expect: { done: 100 } }]);
    runs(turning(101), [{ state: "FAULT" }]);
    runs(turning(5, 5), [{ expect: { done: 5 } }, { expect: { done: 5 } }]);
    runs(turning(6, 5), [{ state: "FAULT" }]);
  });

  test("each call counts its own turns, anew at each scan", () => {
    const held = box("Turn", "function", [pin("out", "INT", "done")],
      "while (done < 4) done++;");
    held.loopLimit = 4;
    const source = project(
      [held],
      [value("a", "INT"), value("b", "INT")],
      ladder(rung(call("Turn", "x", { done: "a" })), rung(call("Turn", "y", { done: "b" }))),
    );
    runs(source, [{ expect: { a: 4, b: 4 } }, { expect: { a: 4, b: 4 } }]);
  });

  test("a loop with constant bounds is written out, whatever the limit", () => {
    const held = box("F", "function", [pin("out", "INT", "s")],
      "for (int i = 0; i < 700; i++) s++;");
    held.loopLimit = 1;
    const source = project([held], [value("s", "INT")], ladder(rung(call("F", "f", { s: "s" }))));
    runs(source, [{ expect: { s: 700 } }]);
    // Longer, it is refused: the board would not give such a loop its time.
    held.code = "for (int i = 0; i < 1001; i++) s++;";
    held.loopLimit = 10000;
    assert.deepEqual(failures(source), ["badLoop F 1:1"]);
  });

  test("the simulator turns and stops as the engine", () => {
    for (const [n, fault] of [[7, null], [100, null], [101, "loopLimit"]] as const) {
      const { binary, places } = compile(turning(n));
      const simulation = new Simulation();
      simulation.load(binary);
      for (let scan = 0; scan < 3; scan++) simulation.step();
      assert.equal(simulation.fault, fault);
      const { area, index } = places.get("done")!;
      if (fault === null) assert.deepEqual(simulation.values([`${area}${index}`]), [n]);
    }
  });
});

// Random loops in loops, left and gone on with anywhere, give what the same text gives in
// JavaScript: both read it alike.
test("random loops give what their text says", { skip: !compilerFound }, () => {
  const random = randomFrom(97);
  const names = ["a", "b", "c"];
  let counters = 0;
  const condition = () => `${names[random(3)]} ${random(2) ? "<" : ">="} ${random(6)}`;
  const any = () => (random(4) === 0 ? `${condition()} && ${condition()}` : condition());
  const statements = (depth: number, loops: number): string => {
    let text = "";
    for (let i = 1 + random(3); i > 0; i--) text += statement(depth, loops) + "\n";
    return text;
  };
  const statement = (depth: number, loops: number): string => {
    const kind = random(depth > 2 ? 4 : 9);
    if (kind === 1 && loops > 0) return random(2) ? "break;" : `if (${any()}) break;`;
    if (kind === 2 && loops > 0) return random(2) ? "continue;" : `if (${any()}) continue;`;
    if (kind < 4) return `${names[random(3)]} += ${1 + random(3)};`;
    if (kind === 4) {
      return `if (${any()}) {\n${statements(depth + 1, loops)}} else {\n${statements(depth + 1, loops)}}`;
    }
    if (kind === 5) {
      return `switch (${names[random(3)]}) {\ncase 0: ${statements(depth + 1, loops)}` +
        `case 1: ${statements(depth + 1, loops)}break;\ndefault: ${statements(depth + 1, loops)}}`;
    }
    // Every loop turns a few times at most, by a counter of its own that goes first.
    const k = `k${counters++}`;
    const turns = 1 + random(2);
    const body = statements(depth + 1, loops + 1);
    if (kind === 6) return `int ${k} = 0;\nwhile (${k} < ${turns}) {\n${k}++;\n${body}}`;
    if (kind === 7) return `int ${k} = 0;\ndo {\n${k}++;\n${body}} while (${k} < ${turns} && ${any()});`;
    return `for (int ${k} = 0; ${k} < ${turns}; ${k}++) {\n${body}}`;
  };
  let run = 0;
  for (let round = 0; round < 400 && run < 150; round++) {
    counters = 0;
    const code = statements(0, 0);
    if (code.length > 1500 || !/while|for/.test(code)) continue;
    const made = new Function(
      `let a = 0, b = 0, c = 0;\n${code.replace(/\bint /g, "let ")}\nreturn { a, b, c };`,
    )() as Record<string, number>;
    const held = box(
      "F",
      "function",
      names.map((name) => pin("out", "DINT", name)),
      code,
    );
    held.loopLimit = 60;
    const source = project(
      [held],
      names.map((name) => value(`_${name}`, "DINT")),
      ladder(rung(call("F", "f", Object.fromEntries(names.map((n) => [n, `_${n}`]))))),
    );
    const { binary, errors, places } = compile(source);
    // Too many loops or too long a program is no matter here.
    if (errors.some((error) => ["tooMany", "tooLarge"].includes(error.code))) continue;
    assert.deepEqual(errors, [], code);
    const refused = runOnEngine(binary!, [
      { expect: { _a: made.a!, _b: made.b!, _c: made.c! } },
    ]);
    if (refused === null) {
      run++;
      continue;
    }
    // The engine refuses what could be too slow: the simulator then says what it does.
    assert.match(String(refused), /too slow/, code);
    const simulation = new Simulation();
    simulation.load(binary);
    simulation.step();
    assert.equal(simulation.fault, null, code);
    const read = names.map((name) => {
      const { area, index } = places.get(`_${name}`)!;
      return `${area}${index}`;
    });
    assert.deepEqual(simulation.values(read), [made.a, made.b, made.c], code);
    run++;
  }
  assert.ok(run >= 100, `${run} programs run`);
});

describe("what loops are refused", () => {
  const refused = (code: string, ...expected: string[]) =>
    assert.deepEqual(failures(one(code)), expected, code);

  test("their form", () => {
    refused("while (n) ;", "notBoolean F 1:8");
    refused("while true ;", "badSyntax F 1:7");
    refused("do ; while (true)", "badSyntax F 1:18");
    refused("do q = 1; until (true);", "badSyntax F 1:11");
    refused("for (int i = 0; i < n; i++, i++) ;", "badSyntax F 1:27");
    refused("for (int i = 0; n; i++) ;", "notBoolean F 1:17");
    refused("for (int i = 0; i < n; q) ;", "badSyntax F 1:25");
    refused("while (n > 0) { int k; } q = k;", "unknownName F 1:30");
    refused("for (int i = 0; i < n; i++) ; q = i;", "unknownName F 1:35");
  });

  test("constant loops that never end, or are too long to be written out", () => {
    refused("for (int i = 0; i < 10; i--) ;", "badLoop F 1:1");
    refused("for (int i = 0; i < 10; i += 0) ;", "badLoop F 1:1");
    refused("for (int i = 0; i < 2000; i++) ;", "badLoop F 1:1");
    refused("for (int i = 32000; i <= 32767; i++) ;", "badLoop F 1:1");
  });

  test("more loops than the engine counts", () => {
    const loops = (count: number) => "while (n > 100) ;\n".repeat(count);
    assert.deepEqual(compiles(one(loops(64))), []);
    assert.ok(failures(one(loops(65))).includes("tooMany F 65:1"));
    // A loop that no run reaches takes no counter.
    const dead = `for (;;) { break; ${loops(80)} }`;
    assert.deepEqual(compiles(one(dead)), []);
  });

  test("the limit of a box", () => {
    const held = box("F", "function", [], "");
    const codes = (loopLimit: unknown) =>
      checkProject(project([{ ...held, loopLimit } as CodeBox], [], ladder())).errors.map(
        (error) => error.code,
      );
    for (const good of [1, 100, 10000]) assert.deepEqual(codes(good), [], String(good));
    for (const bad of [0, 10001, 1.5, "5", null, -1]) {
      assert.deepEqual(codes(bad), ["badLimit"], String(bad));
    }
  });

  test("the editor keeps the limit only when it is not the usual one", () => {
    const context = { board: { inputs: 4, outputs: 4 }, blocks: kStandardBlocks };
    const editor = new Editor(newProject("board"), context, () => {});
    editor.addBox();
    editor.changeBox(0, { loopLimit: 500 });
    assert.equal(editor.project.boxes![0]!.loopLimit, 500);
    editor.changeBox(0, { loopLimit: 0 });
    assert.equal(editor.refused, "badLimit");
    assert.equal(editor.project.boxes![0]!.loopLimit, 500);
    editor.changeBox(0, { loopLimit: 100 });
    assert.equal("loopLimit" in editor.project.boxes![0]!, false);
  });

  test("types of a loop are judged as elsewhere", () => {
    const types: VariableType[] = ["BOOL", "REAL", "TIME"];
    for (const type of types) {
      const source = one("for (int i = 0; i < n; i = x) ;", [pin("out", type, "x")]);
      // The box has one pin more than its call names: only the code is wrong.
      assert.ok(failures(source).includes("typeMismatch F 1:24"), type);
    }
  });
});
