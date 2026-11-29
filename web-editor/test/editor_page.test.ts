// The ladder editor in a real browser, worked with a mouse and a keyboard: a tool is
// chosen, then a place of the drawing. What is built there is compiled and run on the
// engine.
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
    await tab.until(`document.querySelector(".editor g.box")`);
  });
  after(async () => {
    await tab?.close();
    server?.closeAllConnections();
    server?.close();
    board?.close();
  });

  const box = (network: number, path: string) =>
    `[data-network="${network}"] g[data-path="${path}"]`;
  const zone = (network: number, path: string, place: string) =>
    `[data-network="${network}"] [data-zone="${path}|${place}"]`;
  const tool = (name: string) => `[data-tool="${name}"]`;
  const action = (name: string) => `[data-action="${name}"]`;
  const page = (name: string) => `[data-page="${name}"]`;
  const field = (name: string) => `.popover [data-field="${name}"]`;
  const cell = (row: number, name: string) =>
    `tr[data-variable="${row}"] [data-field="${name}"]`;
  const draft = () => tab.read<any>(`JSON.parse(localStorage.getItem("${kDraft}"))`);
  const networks = async () => (await draft()).programs[0].networks;
  const exists = (selector: string) =>
    tab.read<boolean>(`document.querySelector(${JSON.stringify(selector)}) !== null`);
  const errors = () =>
    tab.read<string[]>(`[...document.querySelectorAll(".errors li")].map((li) => li.textContent)`);
  const valueOf = (selector: string) =>
    tab.read<string>(`document.querySelector(${JSON.stringify(selector)}).value`);
  const focused = () => tab.read<string>(`document.activeElement.dataset.field ?? ""`);
  const choose = (selector: string, value: string) =>
    tab.read(`(() => {
      const list = document.querySelector(${JSON.stringify(selector)});
      list.value = ${JSON.stringify(value)};
      list.dispatchEvent(new Event("change", { bubbles: true }));
    })()`);
  // Replaces the content of the field that has the focus.
  async function write(words: string) {
    await tab.read(`document.activeElement.select()`);
    await tab.type(words);
  }
  async function fill(selector: string, words: string) {
    await tab.click(selector);
    await write(words);
    await tab.key("Tab");
  }
  // Chooses a tool, then a place.
  async function put(name: string, target: string) {
    await tab.click(tool(name));
    await tab.click(target);
  }
  // The name is typed where the element has just been put.
  async function give(words: string) {
    assert.equal(await exists(".popover"), true);
    await write(words);
    await tab.key("Enter");
    assert.equal(await exists(".popover"), false);
  }

  // The steps follow one another.
  test("shows the project on the left and the first section", async () => {
    assert.equal(await exists(page("variables")), true);
    assert.equal(await exists(page("board")), true);
    assert.equal(await tab.read(`document.querySelectorAll("[data-program]").length`), 1);
    assert.equal(await tab.read(`document.querySelectorAll("[data-network]").length`), 1);
    // Nothing between brackets when there is nothing to name.
    assert.equal((await errors())[0]!.includes("()"), false);
    // No place is offered until a tool is chosen.
    assert.equal(await exists("[data-zone]"), false);
    assert.equal(await tab.read(`document.querySelector('${action("undo")}').disabled`), true);
  });

  test("variables have their own page", async () => {
    await tab.click(page("variables"));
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
    assert.equal((await draft()).variables.length, 4);
    assert.equal(await tab.read(`document.querySelector('${cell(0, "v-type")}').disabled`), true);
  });

  test("a variable is shared with the outside from its row", async () => {
    const options = (row: number) =>
      tab.read(
        `[...document.querySelector('${cell(row, "v-access")}').options]` +
          `.map((o) => o.value + (o.disabled ? "-" : ""))`,
      );
    // An input cannot be written.
    assert.deepEqual(await options(0), ["internal", "read", "readwrite-"]);
    assert.deepEqual(await options(2), ["internal", "read", "readwrite"]);
    await choose(cell(2, "v-access"), "readwrite");
    assert.equal((await draft()).variables[2].access, "readwrite");
    await choose(cell(2, "v-access"), "internal");
    assert.equal("access" in (await draft()).variables[2], false);
  });

  test("a tool shows where it may go; the name is typed on the element", async () => {
    await tab.click(`[data-program="0"]`);
    await tab.click(tool("contact"));
    assert.equal(await exists(zone(0, "logic", "replace")), true);
    await tab.click(zone(0, "logic", "replace"));
    assert.equal(await focused(), "operand");
    await give("Start");
    // The tool was used once.
    assert.equal(await exists("[data-zone]"), false);
    assert.equal((await networks())[0].logic.operand, "Start");
  });

  test("a click below an element makes a branch", async () => {
    await put("contact", zone(0, "logic", "parallel"));
    await give("Motor");
    assert.deepEqual((await networks())[0].logic, {
      kind: "parallel",
      branches: [
        { kind: "contact", operand: "Start" },
        { kind: "contact", operand: "Motor" },
      ],
    });
  });

  test("builds a self-hold, its stop contact on the wire after the branches", async () => {
    await put("contactOff", zone(0, "logic", "after"));
    await give("Stop");
    await put("coil", zone(0, "outputs[0]", "retype"));
    await give("Motor");
    const [network] = await networks();
    assert.equal(network.logic.items[0].kind, "parallel");
    assert.deepEqual(network.logic.items[1], { kind: "contact", operand: "Stop", negated: true });
    assert.equal(network.outputs[0].target, "Motor");
    assert.deepEqual(await errors(), []);
  });

  test("a drag below several elements makes one branch around them", async () => {
    await tab.click(action("add-network"));
    await put("contact", zone(1, "logic", "replace"));
    await give("Start");
    await put("contact", zone(1, "logic", "after"));
    await give("Stop");
    await tab.click(tool("contact"));
    await tab.drag(
      zone(1, "logic.items[0]", "parallel"),
      zone(1, "logic.items[1]", "parallel"),
    );
    await give("Lamp");
    const { logic } = (await networks())[1];
    assert.equal(logic.kind, "parallel");
    assert.equal(logic.branches[0].items.length, 2);
    assert.equal(logic.branches[1].operand, "Lamp");
    await tab.click(`[data-network="1"] [data-action="rung"]`);
    await tab.click(action("network-remove"));
    assert.equal((await networks()).length, 1);
  });

  test("builds a timer in a second network", async () => {
    await tab.click(action("add-network"));
    await put("contact", zone(1, "logic", "replace"));
    await give("Motor");
    await choose(`[data-field="blockType"]`, "TON");
    await put("block", zone(1, "logic", "after"));
    await fill(field("pin:PT"), "2000");
    // An output of the block into a variable that does not exist yet: it is offered.
    await fill(field("pin:ET"), "Elapsed");
    await tab.click(action("declare-Elapsed"));
    await tab.click(action("close"));
    await put("coil", zone(1, "outputs[0]", "retype"));
    await give("Lamp");
    assert.deepEqual(await errors(), []);
    assert.deepEqual((await draft()).variables.at(-1), { name: "Elapsed", type: "TIME" });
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

  test("a second output is put under the first", async () => {
    await put("set", zone(1, "outputs[0]", "newOutput"));
    await give("%Q0");
    assert.equal((await networks())[1].outputs[1].kind, "set");
    await tab.key("z", true);
    await tab.key("z", true);
    assert.equal((await networks())[1].outputs.length, 1);
  });

  test("a double click opens the element; Escape leaves it as it was", async () => {
    await tab.doubleClick(box(1, "logic.items[0]"));
    assert.equal(await valueOf(field("operand")), "Motor");
    await write("Start");
    await tab.key("Escape");
    assert.equal(await exists(".popover"), false);
    assert.equal((await networks())[1].logic.items[0].operand, "Motor");
    await tab.doubleClick(box(1, "logic.items[0]"));
    await tab.click(field("negated"));
    await tab.click(action("close"));
    assert.equal((await networks())[1].logic.items[0].negated, true);
    await tab.click(action("undo"));
  });

  test("a click elsewhere keeps what was typed", async () => {
    await tab.doubleClick(box(1, "logic.items[0]"));
    await write("Start");
    await tab.click(box(0, "outputs[0]"));
    assert.equal(await exists(".popover"), false);
    assert.equal((await networks())[1].logic.items[0].operand, "Start");
    await tab.click(action("undo"));
  });

  // The form must never move to the element that takes the place of its own.
  test("deleting or taking back closes the form", async () => {
    const first = box(0, "logic.items[0].branches[0]");
    await tab.doubleClick(first);
    await tab.click(action("remove"));
    assert.equal(await exists(".popover"), false);
    await tab.click(action("undo"));
    await put("contact", zone(0, "logic.items[1]", "before"));
    assert.equal(await exists(".popover"), true);
    await tab.click(action("undo"));
    assert.equal(await exists(".popover"), false);
    assert.equal((await networks())[0].logic.items.length, 2);
  });

  test("a button creates the name it shows, and no other", async () => {
    await tab.doubleClick(box(0, "logic.items[1]"));
    await write("Ghost");
    await tab.key("Tab");
    await tab.click(field("operand"));
    await write("Other");
    await tab.click(action("declare-Ghost"));
    const names = (await draft()).variables.map((v: any) => v.name);
    assert.equal(names.includes("Other"), false);
    assert.equal(await exists(action("declare-Other")), true);
    // The line holds the whole form, without a scroll of its own.
    assert.equal(
      await tab.read(`(() => {
        const body = document.querySelector(".popover").closest(".body");
        return body.scrollHeight <= body.clientHeight + 1
          && getComputedStyle(body).overflowX === "auto";
      })()`),
      true,
    );
    await tab.key("Escape");
    // The two names typed.
    await tab.click(action("undo"));
    await tab.click(action("undo"));
    assert.deepEqual(await errors(), []);
  });

  test("a drag between unrelated places changes nothing and keeps the tool", async () => {
    const before = await draft();
    await tab.click(tool("contact"));
    await tab.drag(zone(0, "outputs[0]", "condition"), zone(0, "logic.items[1]", "parallel"));
    assert.deepEqual(await draft(), before);
    assert.equal(await exists("[data-zone]"), true);
    await tab.key("Escape");
  });

  test("on the page of the board, keys change nothing", async () => {
    const before = await draft();
    await tab.click(page("board"));
    await tab.key("z", true);
    assert.deepEqual(await draft(), before);
    await tab.click(`[data-program="0"]`);
  });

  test("keys choose the tools, and Escape gives them back", async () => {
    await tab.key("c");
    assert.equal(await exists("[data-zone]"), true);
    assert.equal(
      await tab.read(`document.querySelector('${tool("contact")}').getAttribute("aria-pressed")`),
      "true",
    );
    await tab.key("Escape");
    assert.equal(await exists("[data-zone]"), false);
  });

  test("an error is marked, listed, and leads to its element", async () => {
    await tab.doubleClick(box(0, "logic.items[0].branches[0]"));
    await give("Nothing");
    assert.equal((await errors()).length, 1);
    assert.equal(
      await tab.read(
        `document.querySelector('${box(0, "logic.items[0].branches[0]")}').classList.contains("error")`,
      ),
      true,
    );
    await tab.click(page("variables"));
    await tab.click(".errors li button");
    assert.equal(await exists(`${box(0, "logic.items[0].branches[0]")}.selected`), true);
    await tab.click(action("undo"));
    assert.deepEqual(await errors(), []);
  });

  test("a rung is moved and removed from its number", async () => {
    await tab.click(`[data-network="1"] [data-action="rung"]`);
    await tab.click(action("network-up"));
    assert.equal((await networks())[0].logic.items[1].type, "TON");
    await tab.click(action("undo"));
    await tab.click(action("add-network"));
    await tab.click(`[data-network="2"] [data-action="rung"]`);
    await tab.click(action("network-remove"));
    assert.equal((await networks()).length, 2);
  });

  test("programs are added, renamed, moved and removed in the tree", async () => {
    await tab.click(action("add-program"));
    await fill(`[data-field="program-name"]`, "Lamps");
    const names = async () => (await draft()).programs.map((p: any) => p.name);
    assert.deepEqual(await names(), ["Program1", "Lamps"]);
    assert.equal(await tab.read(`document.querySelector('${action("program-down")}').disabled`), true);
    await tab.click(action("program-up"));
    assert.deepEqual(await names(), ["Lamps", "Program1"]);
    // The tree numbers them in the order they run.
    assert.deepEqual(
      await tab.read(`[...document.querySelectorAll("[data-program] .rank")].map((r) => r.textContent)`),
      ["1", "2"],
    );
    assert.equal(await valueOf(`[data-field="program-name"]`), "Lamps");
    await tab.click(action("program-down"));
    assert.deepEqual(await names(), ["Program1", "Lamps"]);
    await tab.click(action("remove-program"));
    assert.equal((await draft()).programs.length, 1);
  });

  test("a name that is refused says why, and the field shows what is kept", async () => {
    await tab.click(page("variables"));
    const before = await draft();
    await tab.click(cell(1, "v-name"));
    await write("start");
    await tab.key("Enter");
    assert.match(await tab.read(`document.querySelector(".refused").textContent`), /name/i);
    assert.equal(await valueOf(cell(1, "v-name")), "Stop");
    assert.deepEqual(await draft(), before);
    await tab.click(`[data-program="0"]`);
  });

  test("the board has its own page", async () => {
    await tab.click(page("board"));
    await tab.until(`document.body.innerText.includes("factory password")`);
    await tab.click(`[data-program="0"]`);
  });

  test("keeps the program when the language changes and when loaded again", async () => {
    const before = await draft();
    const boxes = () => tab.read<number>(`document.querySelectorAll("g.box").length`);
    const count = await boxes();
    await tab.read(`document.querySelector("header button").click()`);
    await tab.until(`document.documentElement.lang === "fr"`);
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
    assert.equal(await tab.read(`localStorage.getItem("${kDraft}.unreadable")`), "{broken");
    assert.notEqual(await tab.read(`document.querySelector(".draft").textContent`), "");
  });

  test("nothing is blocked and the page does not fail", async () => {
    assert.deepEqual(tab.complaints, []);
  });
});
