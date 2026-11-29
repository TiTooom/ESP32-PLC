// The board worked from the page, in a real browser: transfer, run, stop, read back, with
// the web API and the engine of the firmware behind.
import assert from "node:assert/strict";
import type { Server } from "node:http";
import { after, before, describe, test } from "node:test";
import { startPreview } from "../scripts/preview.ts";
import { compilerFound, startBoard } from "./board.ts";
import type { Board } from "./board.ts";
import { browserPath, startBrowser } from "./browser.ts";
import type { Tab } from "./browser.ts";
import { selfHold } from "./examples.ts";

const missing = (!compilerFound && "g++ not found") || (!browserPath && "no browser found");

const kDraft = "plc.draft.pc_board.00000000000a";

describe("board worked from the page", { skip: missing }, () => {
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
    await tab.read(`localStorage.setItem("${kDraft}",
      ${JSON.stringify(JSON.stringify({ ...selfHold(), board: "pc_board" }))})`);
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
  const says = (selector: string, words: string) =>
    tab.until(
      `document.querySelector("${selector}")?.textContent.includes(${JSON.stringify(words)})`,
    );
  const disabled = (name: string) =>
    tab.read<boolean>(`document.querySelector('${action(name)}').disabled`);
  const exists = (selector: string) =>
    tab.read<boolean>(`document.querySelector('${selector}') !== null`);

  // The steps follow one another.
  test("says that the board has no program", async () => {
    await says(".sync", "No program on the board");
    await says(".state", "Stopped");
    assert.equal(await disabled("run"), true);
    assert.equal(await disabled("stop"), true);
  });

  test("a transfer is confirmed, and can be given up", async () => {
    await click("transfer");
    await says(".confirm", "Board on the PC");
    await says(".confirm", "00000000000a");
    await click("cancel");
    assert.equal(await exists(".confirm"), false);
    await says(".sync", "No program on the board");
  });

  test("transfers, then runs and stops", async () => {
    await click("transfer");
    await click("confirm");
    await says(".outcome", "Transferred");
    await says(".sync", "Same as the board");
    await click("run");
    await says(".confirm", "outputs");
    await click("confirm");
    await says(".state", "Running");
    assert.equal(await disabled("run"), true);
    await click("stop");
    await says(".state", "Stopped");
  });

  const lit = (network: number, path: string) =>
    `document.querySelector('[data-network="${network}"] g[data-path="${path}"]')` +
    `.classList.contains("lit")`;

  test("shows the values of the running program on its drawing", async () => {
    await click("run");
    await click("confirm");
    await says(".live", "Live values");
    // The normally closed contact passes; the start button is not pressed.
    await tab.until(lit(0, "logic.items[1]"));
    assert.equal(await tab.read(lit(0, "logic.items[0].branches[0]")), false);
    assert.equal(await tab.read(lit(0, "outputs[0]")), false);
    await board.setInput(0, true);
    await tab.until(lit(0, "outputs[0]"));
    await tab.until(lit(0, "logic.items[0].branches[0]"));
    await board.setInput(0, false);
    await tab.until(`!${lit(0, "logic.items[0].branches[0]")}`);
    assert.equal(await tab.read(lit(0, "outputs[0]")), true); // holds itself
    await tab.until(
      `document.querySelector('[data-network="1"]').textContent.includes("PT: Delay = 2000")`,
    );
    // Selecting redraws: the values stay.
    await tab.click(`[data-network="0"] g[data-path="outputs[0]"]`);
    assert.equal(await tab.read(lit(0, "outputs[0]")), true);
  });

  test("values are not shown on a program that is not that of the board", async () => {
    await tab.click(`[data-network="0"] [data-field="comment"]`);
    await tab.read("document.activeElement.select()");
    await tab.type("Not sent");
    await tab.key("Tab");
    await tab.until(`document.querySelectorAll("g.box.lit").length === 0`);
    assert.equal(await exists(".live-on"), false);
    await click("undo");
    await tab.until(lit(0, "outputs[0]"));
    await click("stop");
    await says(".state", "Stopped");
  });

  test("a change is shown as differing from the board", async () => {
    await tab.click(`[data-network="0"] [data-field="comment"]`);
    await tab.read("document.activeElement.select()");
    await tab.type("Changed here");
    await tab.key("Tab");
    await says(".sync", "Differs from the board");
  });

  test("a transfer on a running board says that it stops it", async () => {
    await click("transfer");
    await click("confirm");
    await says(".outcome", "Transferred");
    await click("run");
    await click("confirm");
    await says(".state", "Running");
    await click("transfer");
    await says(".confirm", "stopped");
    await click("cancel");
    await says(".state", "Running");
    await click("stop");
    await says(".state", "Stopped");
  });

  test("reads the project of the board, which undo takes back", async () => {
    const before = await tab.read<string>(`localStorage.getItem("${kDraft}")`);
    await tab.click(`[data-network="0"] [data-field="comment"]`);
    await tab.read("document.activeElement.select()");
    await tab.type("Mine");
    await tab.key("Tab");
    await click("load");
    await click("confirm");
    await says(".outcome", "Project read");
    assert.equal(await tab.read(`localStorage.getItem("${kDraft}")`), before);
    await says(".sync", "Same as the board");
    await click("undo");
    await says(".sync", "Differs from the board");
  });

  test("a program with errors cannot be sent, and says why", async () => {
    await click("add-network");
    await click("transfer");
    await click("confirm");
    await says(".outcome", "Correct the errors first");
    await click("undo");
  });

  test("a board that stops answering is said", async () => {
    server.closeAllConnections();
    const port = (server.address() as { port: number }).port;
    await new Promise((done) => server.close(done));
    await says(".state", "No answer");
    await click("transfer");
    await click("confirm");
    await says(".outcome", "does not answer");
    server = await startPreview(board, port);
    await says(".state", "Stopped");
  });

  test("a question left open does not survive a logout", async () => {
    await click("transfer");
    assert.equal(await exists(".confirm"), true);
    await tab.click(`[data-page="board"]`);
    await tab.click(`.board-page .card > button`);
    await tab.until(`!document.querySelector(".editor")`);
    await tab.read(`(() => {
      const form = document.querySelector("form");
      form.elements.namedItem("password").value = "correct horse";
      form.requestSubmit();
    })()`);
    await tab.until(`document.querySelector(".editor")`);
    assert.equal(await exists(".confirm"), false);
  });

  test("nothing is blocked and the page does not fail", async () => {
    // The server that was closed leaves refused connections; a request still under way at
    // a logout is answered 401.
    const expected = /ERR_(CONNECTION|EMPTY)|status of 401/;
    const others = tab.complaints.filter((line) => !expected.test(line));
    assert.deepEqual(others, []);
  });
});
