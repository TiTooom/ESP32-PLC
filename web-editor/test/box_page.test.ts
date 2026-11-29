// Code boxes written in a real browser, tried on their bench, put in a ladder network and
// in a chart, then run on the engine.
import assert from "node:assert/strict";
import type { Server } from "node:http";
import { after, before, describe, test } from "node:test";
import { startPreview } from "../scripts/preview.ts";
import { compile } from "../src/compiler/compile.ts";
import { startBoard } from "./board.ts";
import type { Board } from "./board.ts";
import { browserPath, startBrowser } from "./browser.ts";
import type { Tab } from "./browser.ts";
import { compilerFound, runOnEngine } from "./engine.ts";

const missing = (!compilerFound && "g++ not found") || (!browserPath && "no browser found");

const kDraft = "plc.draft.pc_board.00000000000a";

describe("code boxes in a browser", { skip: missing }, () => {
  let board: Board;
  let server: Server;
  let tab: Tab;

  before(async () => {
    board = startBoard();
    server = await startPreview(board, 0);
    tab = await startBrowser("en-US");
    await tab.open(`http://127.0.0.1:${(server.address() as { port: number }).port}/`);
    await tab.until(`document.querySelector("input[name=repeated]")`);
    await tab.read(`(() => {
      const form = document.querySelector("form");
      form.elements.namedItem("password").value = "correct horse";
      form.elements.namedItem("repeated").value = "correct horse";
      form.requestSubmit();
    })()`);
    await tab.until(`document.querySelector(".editor g.box")`);
  });
  after(async () => {
    await tab?.close();
    server?.closeAllConnections();
    server?.close();
    board?.close();
  });

  const action = (name: string) => `[data-action="${name}"]`;
  const click = (name: string) => tab.click(action(name));
  const pin = (row: number, name: string) => `tr[data-pin="${row}"] [data-field="${name}"]`;
  const field = (name: string) => `[data-field="${name}"]`;
  const popover = (name: string) => `.popover [data-field="${name}"]`;
  const draft = () => tab.read<any>(`JSON.parse(localStorage.getItem("${kDraft}"))`);
  const exists = (selector: string) =>
    tab.read<boolean>(`document.querySelector(${JSON.stringify(selector)}) !== null`);
  const errors = () =>
    tab.read<string[]>(`[...document.querySelectorAll(".errors li")].map((li) => li.textContent)`);
  const shown = (name: string) =>
    tab.read<string>(`document.querySelector('[data-bench-value="${name}"]').textContent`);
  const choose = (selector: string, value: string) =>
    tab.read(`(() => {
      const list = document.querySelector(${JSON.stringify(selector)});
      list.value = ${JSON.stringify(value)};
      list.dispatchEvent(new Event("change", { bubbles: true }));
    })()`);
  async function fill(selector: string, words: string) {
    await tab.click(selector);
    await tab.read(`document.activeElement.select()`);
    await tab.type(words);
    await tab.key("Tab");
  }
  // Writes the code: leaving the field is what keeps it.
  async function write(code: string) {
    await tab.click("textarea.code");
    await tab.read(`document.activeElement.select()`);
    await tab.type(code);
    await tab.click(".box-page h3");
  }

  // The steps follow one another.
  test("a box is created, with its pins in a table", async () => {
    await click("add-box");
    await fill(field("box-name"), "Adder");
    await choose(field("box-kind"), "block");
    const wanted = [
      ["add", "BOOL", "in"],
      ["by", "INT", "in"],
      ["total", "INT", "out"],
      ["seen", "DINT", "memory"],
    ] as const;
    for (const [row, [name, type, direction]] of wanted.entries()) {
      await click("add-pin");
      await fill(pin(row, "p-name"), name);
      await choose(pin(row, "p-type"), type);
      await choose(pin(row, "p-direction"), direction);
    }
    await fill(pin(3, "p-initial"), "5");
    const box = (await draft()).boxes[0];
    assert.equal(box.name, "Adder");
    assert.deepEqual(box.pins[3], { name: "seen", type: "DINT", direction: "memory", initial: 5 });
  });

  test("what is wrong in the code is said with its line, and leads there", async () => {
    await write("if (add) {\n    total += oops;\n}");
    assert.match((await errors()).join(), /Adder, line 2/);
    await tab.click(".code-errors button");
    assert.equal(
      await tab.read(`document.activeElement.selectionStart`),
      "if (add) {\n    total += ".length,
    );
    await write("if (add) {\n    total += by;\n    seen++;\n}");
    assert.deepEqual((await errors()).filter((line) => line.includes("Adder")), []);
  });

  test("the bench tries the box alone", async () => {
    await tab.click(field("bench-add"));
    await fill(field("bench-by"), "4");
    await click("bench-step");
    assert.equal(await shown("total"), "4");
    assert.equal(await shown("seen"), "6");
    await click("bench-run");
    await tab.until(`Number(document.querySelector('[data-bench-value="total"]').textContent) > 20`);
    await click("bench-run");
    await click("bench-restart");
    await click("bench-step");
    assert.equal(await shown("total"), "4");
  });

  test("the box is a block of the ladder", async () => {
    await tab.click(`[data-program="0"] button`);
    await choose(field("blockType"), "Adder");
    await tab.click(`[data-tool="block"]`);
    await tab.click(`[data-zone="logic|replace"]`);
    await fill(popover("pin:by"), "2");
    await fill(popover("pin:total"), "sum");
    await click("declare-sum");
    await click("close");
    await tab.click(`[data-tool="coil"]`);
    await tab.click(`[data-zone="outputs[0]|retype"]`);
    await tab.type("%Q0");
    await tab.key("Enter");
    const [network] = (await draft()).programs[0].networks;
    assert.deepEqual(network.logic, {
      kind: "block",
      type: "Adder",
      name: "Adder1",
      pins: { by: 2, total: "sum" },
    });
    assert.deepEqual(await errors(), []);
  });

  test("and an action of a step", async () => {
    await click("add-chart");
    await tab.click(`[data-tool="action"]`);
    await tab.click(`.chart [data-zone="chart[0]|on"]`);
    await choose(popover("actionKind"), "call");
    await fill(popover("name"), "second");
    await fill(popover("pin:by"), "10");
    await fill(popover("pin:total"), "other");
    await click("declare-other");
    await click("close");
    assert.deepEqual((await draft()).programs[1].chart[0].actions, [
      { kind: "call", type: "Adder", name: "second", pins: { by: 10, total: "other" } },
    ]);
    assert.deepEqual(await errors(), []);
  });

  test("what is built runs on the engine, and in the simulation", async () => {
    const { binary, errors: found } = compile(await draft());
    assert.deepEqual(found, []);
    assert.equal(
      runOnEngine(binary!, [
        // The ladder box has its power from the left rail only as its first boolean input.
        { expect: { sum: 2, other: 0 } },
        { expect: { sum: 4, other: 0 } },
      ]),
      null,
    );
    await click("simulate");
    await click("sim-step");
    await click("sim-step");
    await tab.until(`document.querySelector('.chart g[data-path="chart[0]"]').classList.contains("lit")`);
    await click("simulate");
  });

  test("a pin renamed is followed by the code and the calls", async () => {
    await tab.click(`[data-box="0"]`);
    await fill(pin(1, "p-name"), "amount");
    const project = await draft();
    assert.match(project.boxes[0].code, /total \+= amount;/);
    assert.deepEqual(project.programs[0].networks[0].logic.pins, { amount: 2, total: "sum" });
    assert.deepEqual(await errors(), []);
  });

  test("removed, its calls are said to have no box", async () => {
    await click("remove-box");
    assert.equal(await exists(".box-page"), false);
    assert.equal((await errors()).length > 0, true);
    // The call of the chart still shows the name it has.
    await tab.doubleClick(`.chart [data-path="chart[0].actions[0]"]`);
    assert.equal(await tab.read(`document.querySelector('${popover("boxType")}').value`), "Adder");
    await click("close");
    await click("undo");
    assert.deepEqual(await errors(), []);
  });

  test("the bench of a removed box is not that of the next one", async () => {
    await tab.click(`[data-box="0"]`);
    await fill(field("bench-amount"), "7");
    await click("remove-box");
    await click("undo");
    await tab.click(`[data-box="0"]`);
    assert.equal(await tab.read(`document.querySelector('${field("bench-amount")}').value`), "0");
  });

  test("a time of the bench is typed as in the code", async () => {
    await click("add-box");
    await click("add-pin");
    await choose(pin(0, "p-type"), "TIME");
    await fill(field("bench-pin1"), "1m5s");
    assert.equal(
      await tab.read(`document.querySelector('${field("bench-pin1")}').value`),
      "65000",
    );
  });

  test("a Tab in the code is kept, and never overflows it", async () => {
    await write("");
    await tab.click("textarea.code");
    await tab.key("Tab");
    await tab.click(".box-page h3");
    assert.equal((await draft()).boxes[1].code, "    ");
    const long = "//" + "x".repeat(3998); // as long as a code may be
    await write(long);
    await tab.click("textarea.code");
    await tab.key("Tab");
    await tab.click(".box-page h3");
    assert.equal((await draft()).boxes[1].code, long);
    assert.equal(await tab.read(`document.querySelector("textarea.code").value`), long);
  });

  test("the code is typed as in C, with its lines numbered and coloured", async () => {
    const value = () => tab.read<string>(`document.querySelector("textarea.code").value`);
    const shown = (query: string) =>
      tab.read<string[]>(
        `[...document.querySelectorAll("${query}")].map((part) => part.textContent)`,
      );
    await write("");
    await tab.click("textarea.code");
    await tab.type("if (true) {");
    await tab.key("Enter");
    await tab.type("int n;");
    await tab.key("Enter");
    await tab.type("n = oops;");
    assert.equal(await value(), "if (true) {\n    int n;\n    n = oops;\n}");
    // Shown while it is typed, before the field is left.
    assert.deepEqual(await shown(".highlight .keyword"), ["if", "true"]);
    assert.deepEqual(await shown(".highlight .type"), ["int"]);
    assert.deepEqual(await shown(".gutter span"), ["1", "2", "3", "4"]);
    // The coloured text lies under the typed one.
    const [typed, coloured] = await tab.read<string[]>(
      `["textarea.code", ".highlight"].map((query) => {
        const part = document.querySelector(query);
        const style = getComputedStyle(part);
        const box = part.getBoundingClientRect();
        return [box.x, box.y, style.font, style.padding, style.tabSize].join();
      })`,
    );
    assert.equal(typed, coloured);
    await tab.click(".box-page h3");
    assert.equal((await draft()).boxes[1].code, "if (true) {\n    int n;\n    n = oops;\n}");
    assert.deepEqual(await shown(".gutter span.wrong"), ["3"]);
    await write("if (true) {\n  int n;\n        }");
    await click("indent-code");
    assert.equal(await value(), "if (true) {\n    int n;\n}");
    assert.equal((await draft()).boxes[1].code, "if (true) {\n    int n;\n}");
    // A brace closing goes back; Escape leaves the field.
    await write("{");
    await tab.click("textarea.code");
    await tab.read(`document.activeElement.value = "{\\n    ";`);
    await tab.key("}");
    assert.equal(await value(), "{\n}");
    await tab.key("Escape");
    assert.equal(await tab.read(`document.activeElement.tagName`), "BODY");
    assert.deepEqual(tab.complaints, []);
  });

  test("the loop limit takes a number only", async () => {
    await fill(field("box-loops"), "500");
    assert.equal((await draft()).boxes[1].loopLimit, 500);
    for (const typed of ["many", "true", "0"]) {
      await fill(field("box-loops"), typed);
      assert.equal((await draft()).boxes[1].loopLimit, 500, typed);
    }
    await fill(field("box-loops"), " ");
    assert.equal("loopLimit" in (await draft()).boxes[1], false);
  });

  test("the block tool places the block its list shows", async () => {
    await tab.click(`[data-program="0"] button`);
    await choose(field("blockType"), "Box2");
    await tab.click(`[data-box="1"]`);
    await click("remove-box");
    await click("add-network");
    const listed = await tab.read<string>(`document.querySelector('${field("blockType")}').value`);
    await tab.click(`[data-tool="block"]`);
    await tab.click(`[data-network="1"] [data-zone="logic|replace"]`);
    await click("close");
    assert.equal((await draft()).programs[0].networks[1].logic.type, listed);
    assert.deepEqual(tab.complaints, []);
  });
});
