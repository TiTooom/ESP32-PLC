// The words of C in the code of a box: switch, break, continue, const, float, several
// names in one declaration and the forms of numbers, run by the engine.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { declaresLocal, renameInCode } from "../src/compiler/box_language.ts";
import { compilerFound } from "./engine.ts";
import { computes, one, failures, compiles } from "./boxed.ts";

describe("the words of C on the engine", { skip: !compilerFound }, () => {
  test("switch: cases, falling through, default", () => {
    const code = `r = 0;
      switch (mode) {
        case 1: r = 10; break;
        case 2:
        case 3: r = 20; break;
        case -4: r = 1;
        case 5: r += 5; break;
        default: r = -1;
      }`;
    const wanted: [number, number][] = [[1, 10], [2, 20], [3, 20], [-4, 6], [5, 5], [9, -1]];
    for (const [mode, r] of wanted) {
      computes(code, [["INT", "mode", mode]], [["INT", "r"]], { r });
    }
  });

  test("switch without a default, on a DINT, with constants as cases", () => {
    const code = `const int A = 2;
      switch (n) { case A * 2: q = 1; break; case 100000: q = 2; break; }
      switch (n) {}
      switch (n + 1) { default: q += 10; }`;
    for (const [n, q] of [[4, 11], [100000, 12], [3, 10]] as const) {
      computes(code, [["DINT", "n", n]], [["INT", "q"]], { q });
    }
  });

  test("break and continue in a loop", () => {
    computes(
      `for (int i = 0; i < 10; i++) { if (i == 2) continue; if (i == n) break; s += i; }
       for (int i = 0; i < 5; i++) { once++; break; }
       for (int i = 0; i < 5; i++) { all++; if (n > 0) continue; else break; }
       for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { if (j == 1) break; pairs++; }`,
      [["INT", "n", 5]],
      [["INT", "s"], ["INT", "once"], ["INT", "all"], ["INT", "pairs"]],
      { s: 8, once: 1, all: 5, pairs: 3 },
    );
    computes(
      "for (int i = 0; i < 5; i++) { all++; if (n > 0) continue; else break; }",
      [["INT", "n", 0]],
      [["INT", "all"]],
      { all: 1 },
    );
  });

  test("a switch in a loop: break leaves the switch, continue goes on with the loop", () => {
    computes(
      `for (int i = 0; i < 4; i++) {
         switch (i) { case 1: continue; case 2: break; default: s += 10; break; }
         s++;
       }`,
      [],
      [["INT", "s"]],
      { s: 23 },
    );
  });

  test("what follows a break or a continue is never run", () => {
    computes(
      `switch (n) { case 1: break; q = 5; default: q = 2; }
       for (int i = 0; i < 3; i++) { switch (n) { default: continue; } q += 100; }
       for (int i = 0; i < 3; i++) { if (n > 0) { break; r = 1; } else { continue; } r = 2; }
       for (int i = 0; i < 3; i++) { { continue; } int k = 1; r += k; }
       s = 7;`,
      [["INT", "n", 1]],
      [["INT", "q"], ["INT", "r"], ["INT", "s"]],
      { q: 0, r: 0, s: 7 },
    );
  });

  test("const, and several names in one declaration", () => {
    computes(
      `const int K = 3, M = K + 1;
       int a = 1, b, c = a + M;
       for (int i = 0; i < K; i++) b += i;
       const dint twice = n * 2;
       const bool yes = n > 0;
       const real half = 0.5;
       r = yes ? c * 100 + b : 0;
       t = twice;
       h = K * half;`,
      [["INT", "n", 21]],
      [["INT", "r"], ["DINT", "t"], ["REAL", "h"]],
      { r: 503, t: 42, h: 1.5 },
    );
  });

  test("float, and numbers written as in C", () => {
    computes(
      `float x = 1.5f, y = 2.5e1;
       r = x + y + .5 + 5. + 1e-1f * 10;
       h = 0x1F + 0Xa;
       w = (float) 3 / 2;`,
      [],
      [["REAL", "r"], ["INT", "h"], ["REAL", "w"]],
      { r: 33, h: 41, w: 1.5 },
    );
  });

  test("a whole number that starts with 0 is in base eight, as in C", () => {
    computes("q = 010 + 007 + 0; r = 010.5 + 00.5;", [], [["INT", "q"], ["REAL", "r"]], {
      q: 15,
      r: 11,
    });
  });

  test("and, or, exclusive or into a boolean", () => {
    const code = `bool a = true, b = false, c = true;
      a &= x; b |= x; c ^= x; q = a; r = b; s = c;`;
    for (const x of [0, 1]) {
      computes(
        code,
        [["BOOL", "x", x]],
        [["BOOL", "q"], ["BOOL", "r"], ["BOOL", "s"]],
        { q: x, r: x, s: 1 - x },
      );
    }
  });
});

describe("words of C refused where they are", () => {
  const refused = (code: string, ...expected: string[]) =>
    assert.deepEqual(failures(one(code)), expected, code);

  test("break and continue outside what they leave", () => {
    refused("break;", "badBreak F 1:1");
    refused("if (n > 0) continue;", "badBreak F 1:12");
    refused("switch (n) { case 1: continue; }", "badBreak F 1:22");
  });

  test("a switch and its cases", () => {
    refused("switch (n) { case 1: break; case 1: break; }", "badSwitch F 1:34");
    refused("switch (n) { case n: break; }", "badSwitch F 1:19");
    refused("switch (n) { default: ; default: ; }", "badSwitch F 1:25");
    refused("switch (true) { }", "typeMismatch F 1:9");
    refused("switch (1.5) { }", "typeMismatch F 1:9");
    refused("switch (n) { q = 1; case 1: ; }", "badSyntax F 1:14");
    refused("switch (n) { case 1 q = 1; }", "badSyntax F 1:21");
    refused("switch (n) { case 1: int k; case 2: q = k; }", "unknownName F 1:41");
    // What is dead is judged all the same.
    refused("switch (n) { default: break; oops = 1; }", "unknownName F 1:30");
  });

  test("a constant is not written, and has a value", () => {
    refused("const int k;", "badSyntax F 1:12");
    refused("const int k = 1; k = 2;", "notWritable F 1:18");
    refused("const int k = 1; k++;", "notWritable F 1:18");
    refused("const k = 1;", "badSyntax F 1:7");
    refused("const int k = 40000;", "typeMismatch F 1:1");
  });

  test("names and types in a declaration of several", () => {
    refused("int a, a;", "duplicateName F 1:8");
    refused("int a, b = true;", "typeMismatch F 1:8");
    refused("int a, if;", "badSyntax F 1:8");
    refused("int a b;", "badSyntax F 1:7");
    refused("q &= 1;", "typeMismatch F 1:1");
    refused("bool b = true; b &= n;", "typeMismatch F 1:16");
  });

  test("no digit eight in base eight", () => {
    refused("q = 09;", "badSyntax F 1:5");
  });

  test("what C has and boxes do not", () => {
    for (const code of ["return;", "goto end;", "double d;", "struct s;", "unsigned u;"]) {
      assert.deepEqual(failures(one(code))[0]!.split(" ")[0], "notSupported", code);
    }
  });

  test("a switch deep in switches is bounded", () => {
    const deep = "switch (n) { default: ".repeat(40) + "}".repeat(40);
    assert.equal(failures(one(deep))[0]!.split(" ")[0], "tooDeep");
    assert.deepEqual(compiles(one("switch (n) { default: ".repeat(8) + "}".repeat(8))), []);
  });
});

test("names of a declaration of several are known to the renaming", () => {
  const code = "int a, b = f(1, 2), c; const float d = 1; for (int e = 0, g;;) ;";
  for (const name of ["a", "b", "c", "d", "e", "g", "C"]) {
    assert.equal(declaresLocal(code, name), true, name);
  }
  for (const name of ["f", "h"]) assert.equal(declaresLocal(code, name), false, name);
  assert.equal(declaresLocal("x = a, b; q = (int) z;", "b"), false);
  assert.equal(declaresLocal("q = (int) z;", "z"), false);
  assert.equal(renameInCode("case N: n &= m;", "n", "k"), "case k: k &= m;");
});
