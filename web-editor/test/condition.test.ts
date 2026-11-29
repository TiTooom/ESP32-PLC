// The conditions of a GRAFCET, written as text.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { isFault, parseCondition, usesOf } from "../src/model/condition.ts";
import type { Expression } from "../src/model/condition.ts";
import { randomFrom } from "./random.ts";

// The tree of a condition written back with every parenthesis.
function shown(tree: Expression): string {
  switch (tree.kind) {
    case "constant":
      return String(tree.value).toUpperCase();
    case "operand":
      return tree.name;
    case "not":
      return `NOT ${shown(tree.of)}`;
    case "and":
    case "or":
    case "xor":
      return `(${tree.items.map(shown).join(` ${tree.kind.toUpperCase()} `)})`;
    case "rise":
      return `RE(${tree.name})`;
    case "fall":
      return `FE(${tree.name})`;
    case "delay":
      return `${tree.ms}ms/X${tree.step}`;
    case "compare": {
      const side = (value: typeof tree.left) =>
        `${value.operand}${value.duration === true ? "ms" : ""}`;
      return `[${side(tree.left)} ${tree.op} ${side(tree.right)}]`;
    }
  }
}

function reads(text: string, expected: string): void {
  const tree = parseCondition(text);
  assert.ok(!isFault(tree), `${text}: ${JSON.stringify(tree)}`);
  assert.equal(shown(tree), expected, text);
}

// at: the part of the text that cannot be read, "" for the end of the text.
function refuses(text: string, at: string): void {
  const tree = parseCondition(text);
  assert.ok(isFault(tree), `${text} was read`);
  assert.equal(tree.at, at, text);
}

describe("a condition", () => {
  test("holds names, addresses and pins", () => {
    reads("Start", "Start");
    reads("  _a1  ", "_a1");
    reads("%I0", "%I0");
    reads("%Q12", "%Q12");
    reads("Delay.Q", "Delay.Q");
    reads("X3", "X3");
  });

  test("holds constants, also as 1 and 0", () => {
    reads("TRUE", "TRUE");
    reads("false", "FALSE");
    reads("1", "TRUE");
    reads("0", "FALSE");
  });

  test("binds NOT, then AND, then XOR, then OR", () => {
    reads("a OR b AND c", "(a OR (b AND c))");
    reads("a AND b OR c AND d", "((a AND b) OR (c AND d))");
    reads("a XOR b AND c OR d", "((a XOR (b AND c)) OR d)");
    reads("NOT a AND b", "(NOT a AND b)");
    reads("NOT (a AND b)", "NOT (a AND b)");
    reads("not not a", "NOT NOT a");
    reads("(a or b) and c", "((a OR b) AND c)");
    reads("a AND b AND c", "(a AND b AND c)");
    reads("((a))", "a");
  });

  test("holds edges", () => {
    reads("RE(a)", "RE(a)");
    reads("fe ( %I2 )", "FE(%I2)");
    reads("RE(X1) AND b", "(RE(X1) AND b)");
    // Without a parenthesis, RE and FE are names as any other.
    reads("re AND Fe", "(re AND Fe)");
  });

  test("holds the time a step has been active", () => {
    reads("2s/X3", "2000ms/X3");
    reads("500ms / x12", "500ms/X12");
    reads("1m30s/X0", "90000ms/X0");
    reads("1min/X1", "60000ms/X1");
    reads("1h2m3s4ms/X1", "3723004ms/X1");
    reads("1.5s/X1", "1500ms/X1");
    reads("T#2s/X1", "2000ms/X1");
    reads("t#2s/X1", "2000ms/X1");
    reads("0ms/X1", "0ms/X1");
    reads("NOT 2s/X3 AND a", "(NOT 2000ms/X3 AND a)");
  });

  test("holds comparisons", () => {
    reads("Count > 3", "[Count > 3]");
    reads("Count>=-3", "[Count >= -3]");
    reads("Level <= 2.5", "[Level <= 2.5]");
    reads("a <> b", "[a <> b]");
    reads("T.ET < 2s", "[T.ET < 2000ms]");
    reads("%IW0 = 100 AND a", "([%IW0 = 100] AND a)");
    reads("3 < Count", "[3 < Count]");
    reads("a = TRUE", "[a = true]");
    reads("NOT Count = 1", "NOT [Count = 1]");
  });

  test("says where it cannot be read", () => {
    refuses("", "");
    refuses("   ", "");
    refuses("a AND", "");
    refuses("a b", "b");
    refuses("(a", "");
    refuses("a)", ")");
    refuses("a & b", "&");
    refuses("!a", "!");
    refuses("AND a", "AND");
    refuses("5", "5");
    refuses("2.5 AND a", "2.5");
    refuses("2s", "2s");
    refuses("2s AND a", "2s");
    refuses("2s/a", "a");
    refuses("2s/X", "X");
    refuses("2s/X03", "X03");
    refuses("2s/", "");
    refuses("a/X1", "/");
    refuses("RE(1)", "1");
    refuses("RE(a AND b)", "AND");
    refuses("a <", "");
    refuses("a < < b", "<");
    refuses("(a AND b) = c", "=");
    refuses("1.5ms/X1", "1.5ms");
    refuses("600h/X1", "600h");
    refuses("2s1h/X1", "2s1h");
    refuses("%X1", "%X1");
    refuses("%I999", "%I999");
    refuses("a.b.c", "a.b.c");
    refuses("1abc", "1abc");
  });

  test("bounds its nesting and its length", () => {
    const nested = (depth: number) => `${"(".repeat(depth)}a${")".repeat(depth)}`;
    reads(nested(16), "a");
    refuses(nested(17), "(");
    refuses(`${"NOT ".repeat(17)}a`, "NOT");
    refuses("a".repeat(201), "");
  });

  test("never throws, whatever the text", () => {
    const random = randomFrom(7);
    const pieces = [
      "a", " ", "(", ")", "AND", "OR", "NOT", "RE", "FE", "2s", "/", "X1", "=", "<", ">",
      "%I", "0", "-", ".", "T#", "é", "\u0000", "!", "ms",
    ];
    for (let i = 0; i < 5000; i++) {
      let text = "";
      const length = random(14);
      for (let j = 0; j < length; j++) text += pieces[random(pieces.length)];
      assert.doesNotThrow(() => parseCondition(text), JSON.stringify(text));
    }
  });
});

test("what a condition reads", () => {
  const tree = parseCondition("a AND RE(%I1) OR 2s/X3 AND Count > 3 AND FE(a) AND 2 < 3");
  assert.ok(!isFault(tree));
  assert.deepEqual(usesOf(tree), {
    booleans: ["a", "%I1", "a"],
    values: ["Count"],
    steps: [3],
  });
});
