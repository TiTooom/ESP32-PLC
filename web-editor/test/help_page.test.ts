// The "?" buttons in a real browser: each opens its window, which leaves the work as it was.
import assert from "node:assert/strict";
import type { Server } from "node:http";
import { after, before, describe, test } from "node:test";
import { startPreview } from "../scripts/preview.ts";
import { kHelp, kTopics } from "../src/ui/help_text.ts";
import type { Topic } from "../src/ui/help_text.ts";
import { compilerFound, startBoard } from "./board.ts";
import type { Board } from "./board.ts";
import { browserPath, startBrowser } from "./browser.ts";
import type { Tab } from "./browser.ts";

const missing = (!compilerFound && "g++ not found") || (!browserPath && "no browser found");

describe("help in a browser", { skip: missing }, () => {
  let board: Board;
  let server: Server;
  let tab: Tab;
  const seen = new Set<Topic>();

  before(async () => {
    board = startBoard();
    server = await startPreview(board, 0);
    tab = await startBrowser("en-US");
    await tab.open(`http://127.0.0.1:${(server.address() as { port: number }).port}/`);
    await tab.until(`document.querySelector("input[name=repeated]")`);
  });
  after(async () => {
    await tab?.close();
    server?.closeAllConnections();
    server?.close();
    board?.close();
  });

  const exists = (selector: string) =>
    tab.read<boolean>(`document.querySelector(${JSON.stringify(selector)}) !== null`);
  const title = () => tab.read<string>(`document.querySelector("dialog[open] h2").textContent`);
  const click = (selector: string) => tab.click(selector);
  const shut = async () => {
    await tab.until(`!document.querySelector("dialog")`);
  };

  // Opens the help of a topic where its button is, reads it, and closes it.
  async function open(topic: Topic, language: "en" | "fr" = "en") {
    await click(`[data-help="${topic}"]`);
    assert.equal(await title(), kHelp[language][topic].title);
    await click(`dialog [data-action="close-help"]`);
    await shut();
    seen.add(topic);
  }

  // The steps follow one another.
  test("is offered before any login, and keeps what was typed", async () => {
    await click("input[name=password]");
    await tab.type("correct horse");
    await open("access");
    await open("start");
    assert.equal(
      await tab.read(`document.querySelector("input[name=password]").value`),
      "correct horse",
    );
    await tab.read(`(() => {
      const form = document.querySelector("form");
      form.elements.namedItem("repeated").value = "correct horse";
      form.requestSubmit();
    })()`);
    await tab.until(`document.querySelector(".editor g.box")`);
  });

  test("explains the parts of the editor", async () => {
    for (const topic of ["transfer", "programs", "ladder", "errors"] as const) await open(topic);
    await click(`[data-action="simulate"]`);
    await open("simulation");
    await click(`[data-action="simulate"]`);
  });

  test("opens from a form, which stays, and closes by Escape alone", async () => {
    await click(`[data-tool="contact"]`);
    await click(`[data-zone="logic|replace"]`);
    await open("operands");
    assert.equal(await exists(".popover"), true);
    await click(`[data-help="operands"]`);
    // The keys of the editor do nothing under the window.
    await tab.key("Delete");
    await tab.key("c");
    await tab.key("Escape");
    await shut();
    assert.equal(await exists(".popover"), true);
    assert.equal(await exists("[data-zone]"), false);
    await tab.key("Escape");
    assert.equal(await exists(".popover"), false);
    assert.equal(await exists(`g[data-path="logic"]`), true);

    await click(`g[data-path="outputs[0]"]`);
    await tab.key("Enter");
    await open("coils");
    await tab.key("Escape");
    await click(`[data-tool="block"]`);
    await click(`[data-zone="logic|after"]`);
    await open("blocks");
  });

  test("explains a chart, its steps, conditions and actions", async () => {
    await tab.key("Escape");
    await click(`[data-action="add-chart"]`);
    await open("grafcet");
    await tab.doubleClick(`.chart g[data-path="chart[0]"]`);
    await open("step");
    await tab.key("Escape");
    await click(`[data-tool="step"]`);
    await click(`[data-zone="chart[0]|after"]`);
    await open("conditions");
    await tab.key("Escape");
    await click(`[data-tool="action"]`);
    await click(`[data-zone="chart[0]|on"]`);
    await open("actions");
    await tab.key("Escape");
  });

  test("explains the code boxes, their code and their bench", async () => {
    await click(`[data-action="add-box"]`);
    for (const topic of ["boxes", "code", "bench"] as const) await open(topic);
  });

  test("explains the variables and the page of the board", async () => {
    await click(`[data-page="variables"]`);
    await open("variables");
    await click(`[data-page="board"]`);
    for (const topic of ["board", "network", "autostart", "password"] as const) {
      await open(topic);
    }
  });

  test("closes on a click beside the window", async () => {
    await click(`[data-help="board"]`);
    await tab.read(`document.querySelector("dialog").click()`);
    await shut();
  });

  test("speaks the language of the page", async () => {
    await click("header button.language");
    await tab.until(`document.documentElement.lang === "fr"`);
    await click(`[data-page="board"]`);
    await open("network", "fr");
    await open("start", "fr");
    assert.deepEqual(tab.complaints, []);
  });

  test("has a button for every topic", () => {
    assert.deepEqual([...seen].sort(), [...kTopics].sort());
  });
});
