// The language of the code boxes: what is read, and where what cannot be is said to be.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { isSyntaxFault, kMaxCode, readCode } from "../src/compiler/box_language.ts";
import { randomFrom } from "./random.ts";

const reads = (code: string) => {
  const tree = readCode(code);
  assert.ok(!isSyntaxFault(tree), `${code}: ${JSON.stringify(tree)}`);
  return tree;
};

// place: "line:column" of the fault.
const refuses = (code: string, place: string, fault = "badSyntax") => {
  const result = readCode(code);
  assert.ok(isSyntaxFault(result), `${code} was read`);
  assert.equal(`${result.line}:${result.column}`, place, code);
  assert.equal(result.code, fault, code);
};

describe("the code of a box", () => {
  test("holds declarations, changes, conditions and loops", () => {
    reads("");
    reads("  // nothing\n /* at\n all */ ;");
    reads("int a; dint b = a + 1; real r = 0.5; bool x = true; time t = 2s;");
    reads("a = 1; a += 2; a -= 3; a *= 4; a /= 5; a %= 6; a++; a--; ++a; --a;");
    reads("if (a > 1) b = 2; else if (a == 0) { b = 3; } else { }");
    reads("for (int i = 0; i < 10; i++) s += i;");
    reads("for (dint i = 10; i >= 0; i -= 2) { s += i; }");
    reads("for (int i = 0; i <= 4; ++i) ;");
    reads("x = a ? b : c ? d : e;");
    reads("x = !a && (b || c) != d;");
    reads("x = (int) r + (real) -a * limit(0, b, 10) - abs(c) + min(1, max(2, 3));");
    reads("t = 1m30s + 500ms; r = 2.5;");
    reads("const float k = 1e-3f; int i, j = 0x1F; a &= b; a |= c; a ^= d;");
    reads("switch (a) { case 1: case 2: break; default: { break; } } switch (b) {}");
    reads("if (a) break; else continue;");
    assert.equal(reads("a = 1;\nb = 2;").length, 2);
  });

  test("binds as C does", () => {
    const [assigned] = reads("x = a || b && c == d < e + f * -g;");
    const shown = (node: any): string =>
      node.kind === "binary"
        ? `(${shown(node.left)} ${node.op} ${shown(node.right)})`
        : node.kind === "unary"
          ? `${node.op}${shown(node.of)}`
          : node.name;
    assert.equal(shown((assigned as any).value), "(a || (b && (c == (d < (e + (f * -g))))))");
  });

  test("says where it cannot be read", () => {
    refuses("a = ;", "1:5");
    refuses("a = 1", "1:6");
    refuses("a = 1;\n  b = (2;", "2:9");
    refuses("if a > 1) x = 1;", "1:4");
    refuses("{ a = 1;", "1:9");
    refuses("a = 1 @ 2;", "1:7");
    refuses("/* open", "1:1");
    refuses("a = 08x;", "1:5");
    refuses("a = 3000000000;", "1:5");
    refuses("int if = 1;", "1:5");
    refuses("for (int i = 0; j < 2; i++) ;", "1:17");
    refuses("for (real i = 0; i < 2; i++) ;", "1:6");
    refuses("for (int i = 0; i != 2; i++) ;", "1:19");
    refuses("for (;;) ;", "1:6");
    refuses("a = f(1, 2, 3, 4);", "1:16");
    refuses("a[0] = 1;", "1:2");
    refuses("a.b = 1;", "1:2");
  });

  test("refuses what C has and a box does not", () => {
    refuses("while (a) ;", "1:1", "notSupported");
    refuses("x = 1;\ndo ; while (a);", "2:1", "notSupported");
    refuses("return;", "1:1", "notSupported");
    refuses("goto end;", "1:1", "notSupported");
    refuses("double x = 1;", "1:1", "notSupported");
    refuses("static int x;", "1:1", "notSupported");
    refuses("int* p;", "1:4");
  });

  test("bounds its length and its nesting", () => {
    refuses(`${" ".repeat(kMaxCode)};`, "1:1", "tooMany");
    const deep = (text: string) => assert.equal((readCode(text) as any).code, "tooDeep", text);
    deep(`a = ${"(".repeat(40)}1${")".repeat(40)};`);
    deep(`a = ${"!".repeat(40)}b;`);
    deep(`a = 1${" + 1".repeat(40)};`);
    deep(`${"{".repeat(40)}${"}".repeat(40)}`);
    deep(`${"if (a) ".repeat(40)}x = 1;`);
  });

  test("never throws, whatever the text", () => {
    const random = randomFrom(41);
    const pieces = [
      "a", " ", "\n", "(", ")", "{", "}", ";", "=", "+", "-", "if", "else", "for", "int",
      "1", "2.5", "2s", "++", "<", "?", ":", ",", "&&", "!", "/*", "*/", "//", "é", "\"",
      "switch", "case", "default", "break", "continue", "const", "float", "&=", "1e", ".", "0x",
    ];
    for (let i = 0; i < 5000; i++) {
      let text = "";
      for (let j = random(20); j > 0; j--) text += pieces[random(pieces.length)];
      assert.doesNotThrow(() => readCode(text), JSON.stringify(text));
    }
  });
});
