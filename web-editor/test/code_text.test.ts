// What the keys do in the code of a box, how it is indented and coloured.
import assert from "node:assert/strict";
import { describe, test } from "node:test";
import { closing, enter, format, pieces, shift } from "../src/boxes/code_text.ts";
import type { Edit } from "../src/boxes/code_text.ts";

// A text with its selection written "[...]", or its cursor "|".
function read(marked: string): [string, number, number] {
  if (marked.includes("|") && !marked.includes("||")) {
    const at = marked.indexOf("|");
    return [marked.replace("|", ""), at, at];
  }
  const from = marked.indexOf("[");
  const to = marked.indexOf("]") - 1;
  return [marked.replace("[", "").replace("]", ""), from, to];
}

function applied(code: string, edit: Edit): string {
  const result = code.slice(0, edit.from) + edit.text + code.slice(edit.to);
  if (edit.start === edit.end) {
    return `${result.slice(0, edit.start)}|${result.slice(edit.start)}`;
  }
  const { start, end } = edit;
  return `${result.slice(0, start)}[${result.slice(start, end)}]${result.slice(end)}`;
}

const press = (
  key: (code: string, from: number, to: number) => Edit | null,
  marked: string,
) => {
  const [code, from, to] = read(marked);
  const edit = key(code, from, to);
  return edit === null ? null : applied(code, edit);
};

describe("Enter in the code", () => {
  test("keeps the indentation of the line", () => {
    assert.equal(press(enter, "    a = 1;|"), "    a = 1;\n    |");
    assert.equal(press(enter, "a = 1;|\nb = 2;"), "a = 1;\n|\nb = 2;");
    assert.equal(press(enter, "    a;|  b;"), "    a;\n    |b;");
  });

  test("goes one level in after a brace or a case", () => {
    assert.equal(press(enter, "if (a) {|\n}"), "if (a) {\n    |\n}");
    assert.equal(press(enter, "{\n    x = 1; {| // y\n    }\n}"),
      "{\n    x = 1; {\n        |// y\n    }\n}");
    assert.equal(press(enter, "    case 1:|"), "    case 1:\n        |");
    assert.equal(press(enter, "    default :|"), "    default :\n        |");
    // A brace in a comment opens nothing.
    assert.equal(press(enter, "a; // {|"), "a; // {\n|");
  });

  test("closes the brace that has no end yet", () => {
    assert.equal(press(enter, "    if (a) {|"), "    if (a) {\n        |\n    }");
    assert.equal(press(enter, "while (a) {|}"), "while (a) {\n    |\n}");
    // Not before text that would end up outside.
    assert.equal(press(enter, "if (a) {| b = 1;"), "if (a) {\n    |b = 1;");
  });

  test("replaces what is selected", () => {
    assert.equal(press(enter, "    a[ = 1];"), "    a\n    |;");
  });
});

describe("a closing brace", () => {
  test("goes back to the line of the one it closes", () => {
    assert.equal(press(closing, "if (a) {\n    b;\n    |"), "if (a) {\n    b;\n}|");
    assert.equal(press(closing, "    {\n        {\n        }\n        |"),
      "    {\n        {\n        }\n    }|");
  });

  test("is left to the field after text, or without an opening one", () => {
    assert.equal(press(closing, "{ a; |"), null);
    assert.equal(press(closing, "    |"), null);
    assert.equal(press(closing, "// {\n    |"), null);
  });
});

describe("Tab in the code", () => {
  const tab = (code: string, from: number, to: number) => shift(code, from, to, false);
  const back = (code: string, from: number, to: number) => shift(code, from, to, true);

  test("goes to the next column of four", () => {
    assert.equal(press(tab, "|"), "    |");
    assert.equal(press(tab, "ab|c"), "ab  |c");
  });

  test("moves the selected lines in or out", () => {
    assert.equal(press(tab, "a[;\n\nb];\nc;"), "[    a;\n\n    b;]\nc;");
    assert.equal(press(back, "[    a;\n  b;\n]c;"), "[a;\nb;]\nc;");
  });

  test("takes one level from the line of the cursor", () => {
    assert.equal(press(back, "        a|;"), "    a|;");
    assert.equal(press(back, "  |a;"), "|a;");
    assert.equal(press(back, "a|;"), "a|;");
  });
});

describe("indenting the code", () => {
  test("follows the braces, the cases and the lines without braces", () => {
    const code = [
      "  int n = 0;",
      "switch (mode) {",
      "case 1:",
      "n = 1;",
      "        break;",
      "      default: {",
      "n = 2;",
      "}",
      "}",
      "if (n > 0)",
      "n--;",
      "else",
      "n++;",
      "for (;;)",
      "{",
      "break; // }",
      "}",
      "    ",
      "/* kept {",
      "     as typed */",
      "do {",
      "n++;",
      "} while (n < 3);",
    ].join("\n");
    const wanted = [
      "int n = 0;",
      "switch (mode) {",
      "    case 1:",
      "        n = 1;",
      "        break;",
      "    default: {",
      "        n = 2;",
      "    }",
      "}",
      "if (n > 0)",
      "    n--;",
      "else",
      "    n++;",
      "for (;;)",
      "{",
      "    break; // }",
      "}",
      "",
      "/* kept {",
      "     as typed */",
      "do {",
      "    n++;",
      "} while (n < 3);",
    ].join("\n");
    assert.equal(format(code), wanted);
    assert.equal(format(wanted), wanted);
  });

  test("never changes more than the room before a line", () => {
    for (const code of ["}}}{", "case:", "/*", "if (", "{\n{\n{", "a\n\n\nb"]) {
      const bare = (text: string) => text.split("\n").map((line) => line.trim());
      assert.deepEqual(bare(format(code)), bare(code), code);
    }
  });
});

test("colours cover the text exactly", () => {
  const code = "if (a) { // x\n  float y = 1.5f + 2s; /* z */ true while_ }";
  const found = pieces(code);
  assert.equal(found.map(([, text]) => text).join(""), code);
  const of = (wanted: string) =>
    found.filter(([kind]) => kind === wanted).map(([, text]) => text);
  assert.deepEqual(of("keyword"), ["if", "true"]);
  assert.deepEqual(of("type"), ["float"]);
  assert.deepEqual(of("number"), ["1.5f", "2s"]);
  assert.deepEqual(of("comment"), ["// x", "/* z */"]);
});
