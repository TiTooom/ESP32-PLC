// The ladder editor in a real browser, worked with a mouse and a keyboard. What is built
// there is compiled and run on the engine.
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

const kDraft = "plc.draft.pc_board";

describe("ladder editor in a browser", { skip: missing }, () => {
  let board: Board;
  let server: Server;
  let tab: Tab;
  let url: string;

  before(async () => {
    board = startBoard();
    server = await startPreview(board, 0);
    url = `http://127.0.0.1:${(server.address() as { port: number }).port}/`;
    tab = await startBrowser("en-US");
    await tab.open(url);
    await tab.until(`document.querySelector("input[name=repeated]")`);
    await tab.read(`(() => {
      const form = document.querySelector("form");
      form.elements.namedItem("password").value = "correct horse";
      form.elements.namedItem("repeated").value = "correct horse";
      form.requestSubmit();
    })()`);
    await tab.until(`document.querySelector(".editor")`);
  });
  after(async () => {
    await tab?.close();
    server?.closeAllConnections();
    server?.close();
    board?.close();
  });

  const box = (network: number, path: string) =>
    `[data-network="${network}"] g[data-path="${path}"]`;
  const action = (name: string) => `[data-action="${name}"]`;
  const field = (name: string) => `.panel [data-field="${name}"]`;
  const cell = (row: number, name: string) =>
    `tr[data-variable="${row}"] [data-field="${name}"]`;
  const draft = () => tab.read<any>(`JSON.parse(localStorage.getItem("${kDraft}"))`);
  const errors = () =>
    tab.read<string[]>(`[...document.querySelectorAll(".errors li")].map((li) => li.textContent)`);
  const valueOf = (selector: string) =>
    tab.read<string>(`document.querySelector(${JSON.stringify(selector)}).value`);
  // Chooses in a list.
  const choose = (selector: string, value: string) =>
    tab.read(`(() => {
      const list = document.querySelector(${JSON.stringify(selector)});
      list.value = ${JSON.stringify(value)};
      list.dispatchEvent(new Event("change", { bubbles: true }));
    })()`);
  // Replaces the content of a field by typing, then leaves it with the Tab key.
  async function fill(selector: string, words: string) {
    await tab.click(selector);
    await tab.read(`document.activeElement.select()`);
    await tab.type(words);
    await tab.key("Tab");
  }
  const side = (value: string) => tab.click(`input[name="side"][value="${value}"]`);
  const selected = () =>
    tab.read<string[]>(
      `[...document.querySelectorAll("g.box.selected")].map((g) => g.dataset.path)`,
    );

  // The steps follow one another.
  test("starts with an empty network that says what is missing", async () => {
    assert.equal(await tab.read(`document.querySelectorAll("[data-network]").length`), 1);
    assert.equal((await errors()).length, 1);
    assert.match((await errors())[0]!, /Main/);
    assert.equal(await tab.read(`document.querySelector('${action("add-contact")}').disabled`), true);
    assert.equal(await tab.read(`document.querySelector('${action("undo")}').disabled`), true);
  });

  test("variables are declared in the table", async () => {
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
    await tab.click(action("add-variable"));
    await fill(cell(4, "v-name"), "Delay");
    await choose(cell(4, "v-type"), "TIME");
    await fill(cell(4, "v-initial"), "2000");
    assert.deepEqual((await draft()).variables.at(-1), {
      name: "Delay",
      type: "TIME",
      initial: 2000,
    });
    // An addressed variable has no value of its own.
    assert.equal(await tab.read(`document.querySelector('${cell(0, "v-initial")}').disabled`), true);
  });

  test("a click leaving a field is not lost", async () => {
    await tab.click(cell(3, "v-comment"));
    await tab.type("The lamp");
    await tab.click(action("add-variable"));
    assert.equal((await draft()).variables.length, 6);
    assert.equal((await draft()).variables[3].comment, "The lamp");
    await tab.click(`tr[data-variable="5"] button`);
    assert.equal((await draft()).variables.length, 5);
  });

  test("builds a self-hold", async () => {
    await tab.click(box(0, "logic"));
    assert.deepEqual(await selected(), ["logic"]);
    await tab.click(action("add-contact"));
    await fill(field("operand"), "Start");
    await side("parallel");
    await tab.click(action("add-contact"));
    await fill(field("operand"), "Motor");
    await tab.click(action("group"));
    assert.deepEqual(await selected(), ["logic.branches[0]", "logic.branches[1]"]);
    await side("after");
    await tab.click(action("add-contact"));
    await fill(field("operand"), "Stop");
    await tab.click(field("negated"));
    await tab.click(box(0, "outputs[0]"));
    await fill(field("target"), "Motor");
    assert.deepEqual(await errors(), []);
  });

  test("builds a timer in a second network", async () => {
    await tab.click(action("add-network"));
    await tab.click(box(1, "logic"));
    await tab.click(action("add-contact"));
    await fill(field("operand"), "Motor");
    await choose(`[data-field="blockType"]`, "TON");
    await tab.click(action("add-block"));
    await fill(field("pin:PT"), "Delay");
    // An output of the block into a variable that does not exist yet.
    await fill(field("pin:ET"), "Elapsed");
    assert.equal((await errors()).length, 2);
    await tab.click(action("declare-Elapsed"));
    await choose(cell(5, "v-type"), "TIME");
    await tab.click(box(1, "outputs[0]"));
    await fill(field("target"), "Lamp");
    assert.deepEqual(await errors(), []);
  });

  test("what was built in the browser runs on the engine", async () => {
    const result = compile(await draft(), { board: { inputs: 2, outputs: 2 } });
    assert.deepEqual(result.errors, []);
    assert.equal(
      runOnEngine(result.binary!, [
        { expect: { Motor: 0, Lamp: 0 } },
        { set: { Start: 1 }, expect: { Motor: 1, Lamp: 0 } },
        { set: { Start: 0 }, expect: { Motor: 1, Lamp: 0 } },
        { ms: 1980, expect: { Lamp: 0 } },
        { ms: 20, expect: { Lamp: 1 } },
        { set: { Stop: 1 }, expect: { Motor: 0, Lamp: 0 } },
      ]),
      null,
    );
  });

  test("an error is marked on its element and leads to it", async () => {
    await tab.click(box(0, "logic.items[1]"));
    await fill(field("operand"), "Nothing");
    assert.equal((await errors()).length, 1);
    assert.equal(
      await tab.read(`document.querySelector('${box(0, "logic.items[1]")}').classList.contains("error")`),
      true,
    );
    await tab.click(box(1, "outputs[0]"));
    await tab.click(".errors li button");
    assert.deepEqual(await selected(), ["logic.items[1]"]);
    await tab.click(action("undo"));
    assert.deepEqual(await errors(), []);
  });

  test("a name that is refused says why and changes nothing", async () => {
    const before = await draft();
    await fill(cell(1, "v-name"), "start");
    assert.match(await tab.read(`document.querySelector(".refused").textContent`), /name/i);
    assert.deepEqual(await draft(), before);
  });

  // A field must never show other than what the program holds.
  test("a field left by Enter shows what is kept", async () => {
    await tab.click(cell(1, "v-name"));
    await tab.read(`document.activeElement.select()`);
    await tab.type("START");
    await tab.key("Enter");
    assert.equal(await valueOf(cell(1, "v-name")), "Stop");
    await tab.click(cell(1, "v-address"));
    await tab.read(`document.activeElement.select()`);
    await tab.type("%i1");
    await tab.key("Enter");
    assert.equal(await valueOf(cell(1, "v-address")), "%I1");
    // The type of a point follows its address.
    assert.equal(await tab.read(`document.querySelector('${cell(1, "v-type")}').disabled`), true);
  });

  test("the keyboard deletes, takes back and makes again", async () => {
    await tab.click(box(0, "logic.items[1]"));
    await tab.key("Delete");
    assert.equal((await draft()).programs[0].networks[0].logic.kind, "parallel");
    await tab.key("z", true);
    assert.equal((await draft()).programs[0].networks[0].logic.kind, "series");
    await tab.key("y", true);
    assert.equal((await draft()).programs[0].networks[0].logic.kind, "parallel");
    await tab.key("z", true);
    await tab.key("Z", true, true);
    assert.equal((await draft()).programs[0].networks[0].logic.kind, "parallel");
    await tab.click(action("undo"));
    assert.equal((await draft()).programs[0].networks[0].logic.kind, "series");
    assert.equal(await valueOf(cell(1, "v-name")), "Stop");
  });

  test("keeps the program when the language changes and when loaded again", async () => {
    const before = await draft();
    const boxes = () => tab.read<number>(`document.querySelectorAll("g.box").length`);
    const count = await boxes();
    await tab.read(`document.querySelector("header button").click()`);
    await tab.until(`document.body.innerText.includes("Variables") && document.documentElement.lang === "fr"`);
    assert.equal(await boxes(), count);
    await tab.read("window.loadedBefore = true");
    await tab.open(url);
    await tab.until(`window.loadedBefore === undefined && document.querySelector("g.box")`);
    assert.equal(await boxes(), count);
    assert.deepEqual(await draft(), before);
  });

  test("a program that cannot be read is set aside and said", async () => {
    await tab.read(`localStorage.setItem("${kDraft}", "{broken")`);
    await tab.read("window.loadedBefore = true");
    await tab.open(url);
    await tab.until(`window.loadedBefore === undefined && document.querySelector("g.box")`);
    assert.equal(
      await tab.read(`localStorage.getItem("${kDraft}.unreadable")`),
      "{broken",
    );
    assert.notEqual(await tab.read(`document.querySelector(".draft").textContent`), "");
  });

  test("nothing is blocked and the page does not fail", async () => {
    assert.deepEqual(tab.complaints, []);
  });
});
