// A chart built in a real browser with a mouse and a keyboard, then run on the engine.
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

describe("GRAFCET editor in a browser", { skip: missing }, () => {
  let board: Board;
  let server: Server;
  let tab: Tab;

  before(async () => {
    board = startBoard();
    server = await startPreview(board, 0);
    const url = `http://127.0.0.1:${(server.address() as { port: number }).port}/`;
    tab = await startBrowser("en-US");
    await tab.open(url);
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

  const box = (path: string) => `.chart g[data-path="${path}"]`;
  const zone = (path: string, place: string) => `.chart [data-zone="${path}|${place}"]`;
  const tool = (name: string) => `[data-tool="${name}"]`;
  const action = (name: string) => `[data-action="${name}"]`;
  const field = (name: string) => `.popover [data-field="${name}"]`;
  const cell = (row: number, name: string) =>
    `tr[data-variable="${row}"] [data-field="${name}"]`;
  const draft = () => tab.read<any>(`JSON.parse(localStorage.getItem("${kDraft}"))`);
  const chart = async () => (await draft()).programs[0].chart;
  const exists = (selector: string) =>
    tab.read<boolean>(`document.querySelector(${JSON.stringify(selector)}) !== null`);
  const errors = () =>
    tab.read<string[]>(`[...document.querySelectorAll(".errors li")].map((li) => li.textContent)`);
  const focused = () => tab.read<string>(`document.activeElement.dataset.field ?? ""`);
  const choose = (selector: string, value: string) =>
    tab.read(`(() => {
      const list = document.querySelector(${JSON.stringify(selector)});
      list.value = ${JSON.stringify(value)};
      list.dispatchEvent(new Event("change", { bubbles: true }));
    })()`);
  async function write(words: string) {
    await tab.read(`document.activeElement.select()`);
    await tab.type(words);
  }
  async function fill(selector: string, words: string) {
    await tab.click(selector);
    await write(words);
    await tab.key("Tab");
  }
  async function put(name: string, target: string) {
    await tab.click(tool(name));
    await tab.click(target);
  }
  async function give(words: string) {
    assert.equal(await exists(".popover"), true);
    await write(words);
    await tab.key("Enter");
    assert.equal(await exists(".popover"), false);
  }

  // The steps follow one another.
  test("a GRAFCET program starts with its initial step", async () => {
    await tab.click(`[data-page="variables"]`);
    const wanted = [
      ["Start", "%I0"],
      ["Stop", "%I1"],
      ["Motor", "%Q0"],
      ["Lamp", "%Q1"],
    ] as const;
    for (const [row, [name, address]] of wanted.entries()) {
      await tab.click(action("add-variable"));
      await fill(cell(row, "v-name"), name);
      await fill(cell(row, "v-address"), address);
    }
    await tab.click(action("add-chart"));
    // The empty ladder program goes.
    await tab.click(`[data-program="0"] button`);
    await tab.click(action("remove-program"));
    assert.deepEqual(await chart(), [{ kind: "step", number: 0, initial: true }]);
    assert.equal(await exists(box("chart[0]")), true);
    assert.equal(await exists(tool("contact")), false);
    assert.deepEqual(await errors(), []);
  });

  test("a cycle is built with the tools", async () => {
    await put("step", zone("chart[0]", "after"));
    assert.equal(await focused(), "condition");
    await give("Start");
    await put("action", zone("chart[2]", "on"));
    assert.equal(await focused(), "target");
    await give("Motor");
    await put("jump", zone("chart[2]", "after"));
    await give("Stop");
    assert.deepEqual(await chart(), [
      { kind: "step", number: 0, initial: true },
      { kind: "transition", condition: "Start" },
      { kind: "step", number: 1, actions: [{ kind: "continuous", target: "Motor" }] },
      { kind: "transition", condition: "Stop" },
      { kind: "jump", step: 0 },
    ]);
    assert.deepEqual(await errors(), []);
    // Nothing is offered once the tool has been used.
    assert.equal(await exists("[data-zone]"), false);
  });

  test("what is built runs on the engine", async () => {
    const { binary, errors: found } = compile(await draft());
    assert.deepEqual(found, []);
    assert.equal(
      runOnEngine(binary!, [
        { expect: { Motor: 0 } },
        { set: { "%I0": 1 }, expect: { Motor: 1 } },
        { set: { "%I0": 0 }, expect: { Motor: 1 } },
        { set: { "%I1": 1 }, expect: { Motor: 0 } },
      ]),
      null,
    );
  });

  test("a name that nothing declares is created from the form", async () => {
    await tab.doubleClick(box("chart[1]"));
    await write("Go AND NOT Stop");
    await tab.key("Tab");
    assert.match((await errors())[0]!, /transition after step 0/);
    await tab.click(action("declare-Go"));
    assert.deepEqual(await errors(), []);
    await tab.click(action("close"));
    assert.equal((await draft()).variables.length, 5);
  });

  test("the keys choose the tools, and Delete removes", async () => {
    await tab.key("p");
    await tab.click(zone("chart[2]", "on"));
    assert.deepEqual((await chart())[2].branches.length, 2);
    await tab.click(box("chart[2].branches[1][0]"));
    await tab.key("Delete");
    assert.equal((await chart())[2].number, 1);
    await tab.key("o");
    await tab.click(zone("chart[1]", "on"));
    await give("Start");
    assert.equal((await chart())[1].kind, "choice");
    await tab.key("z", true);
    await tab.key("z", true);
    assert.equal((await chart())[1].kind, "transition");
  });

  test("an action is made a stored one, and a jump aimed", async () => {
    await tab.doubleClick(box("chart[2].actions[0]"));
    await choose(field("actionKind"), "set");
    await choose(field("actionOn"), "deactivation");
    await tab.click(action("close"));
    assert.deepEqual((await chart())[2].actions, [
      { kind: "set", target: "Motor", on: "deactivation" },
    ]);
    await tab.doubleClick(box("chart[4]"));
    await choose(field("jump"), "1");
    await tab.click(action("close"));
    assert.deepEqual((await chart())[4], { kind: "jump", step: 1 });
  });

  test("an error leads to its part", async () => {
    await tab.click(box("chart[3]"));
    await tab.key("Enter");
    await write("Stop AND");
    await tab.key("Enter");
    assert.equal(await exists(`${box("chart[3]")}.error`), true);
    await tab.click(box("chart[0]"));
    await tab.click(".errors button");
    assert.equal(await exists(`${box("chart[3]")}.selected`), true);
  });

  test("a removal that would break the chart is refused and said", async () => {
    await tab.key("o");
    await tab.click(zone("chart[1]", "on"));
    await give("Stop");
    await tab.key("j");
    await tab.click(zone("chart[1].branches[1][0]", "after"));
    assert.equal((await chart())[1].branches[1].length, 2);
    await tab.click(box("chart[1].branches[0][0]"));
    await tab.key("Delete");
    assert.match(
      await tab.read<string>(`document.querySelector(".refused").textContent`),
      /without breaking/,
    );
    assert.equal((await chart())[1].kind, "choice");
    assert.deepEqual(tab.complaints, []);
  });

  test("a removal that takes more than what is selected says so", async () => {
    // A step is put in a way of the choice, which its transition then takes along.
    await tab.key("e");
    await tab.click(zone("chart[1].branches[0][0]", "after"));
    await give("Stop");
    const before = await chart();
    await tab.click(box("chart[1].branches[0][0]"));
    await tab.key("Delete");
    assert.match(
      await tab.read<string>(`document.querySelector(".removed").textContent`),
      /Undo/,
    );
    await tab.key("z", true);
    assert.deepEqual(await chart(), before);
  });

  test("is still there after the page is loaded again", async () => {
    const kept = await chart();
    await tab.read(`location.reload()`);
    await tab.until(`document.querySelector('${box("chart[0]")}')`);
    assert.deepEqual(await chart(), kept);
  });
});
