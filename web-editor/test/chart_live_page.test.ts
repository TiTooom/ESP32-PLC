// A chart run on the board and watched in the page: its active steps and its transitions,
// with the web API and the engine of the firmware behind.
import assert from "node:assert/strict";
import type { Server } from "node:http";
import { after, before, describe, test } from "node:test";
import { startPreview } from "../scripts/preview.ts";
import { compilerFound, startBoard } from "./board.ts";
import type { Board } from "./board.ts";
import { browserPath, startBrowser } from "./browser.ts";
import type { Tab } from "./browser.ts";
import { during, first, grafcet, input, jump, output, projectOf, step, when } from "./charts.ts";

const missing = (!compilerFound && "g++ not found") || (!browserPath && "no browser found");

const kDraft = "plc.draft.pc_board.00000000000a";

const project = {
  ...projectOf(
    [input("Start", 0), input("Stop", 1), output("Motor", 0)],
    grafcet(
      "Cycle",
      first(0),
      when("Start"),
      step(1, during("Motor")),
      when("Stop"),
      jump(0),
    ),
  ),
  board: "pc_board",
};

describe("live view of a chart in a browser", { skip: missing }, () => {
  let board: Board;
  let server: Server;
  let tab: Tab;

  before(async () => {
    board = startBoard();
    server = await startPreview(board, 0);
    tab = await startBrowser("en-US");
    await tab.open(`http://127.0.0.1:${(server.address() as { port: number }).port}/`);
    await tab.until(`document.querySelector("input[name=repeated]")`);
    await tab.read(`localStorage.setItem("${kDraft}",
      ${JSON.stringify(JSON.stringify(project))})`);
    await tab.read(`(() => {
      const form = document.querySelector("form");
      form.elements.namedItem("password").value = "correct horse";
      form.elements.namedItem("repeated").value = "correct horse";
      form.requestSubmit();
    })()`);
    await tab.until(`document.querySelector(".chart g.box")`);
  });
  after(async () => {
    await tab?.close();
    server?.closeAllConnections();
    server?.close();
    board?.close();
  });

  const click = (name: string) => tab.click(`[data-action="${name}"]`);
  const says = (selector: string, words: string) =>
    tab.until(
      `document.querySelector("${selector}")?.textContent.includes(${JSON.stringify(words)})`,
    );
  const has = (path: string, kind: string) =>
    `document.querySelector('.chart g[data-path="${path}"]').classList.contains("${kind}")`;
  const shows = (path: string, kind: string) => tab.read<boolean>(has(path, kind));

  // The steps follow one another.
  test("shows the initial step of the running chart, and what waits", async () => {
    await click("transfer");
    await click("confirm");
    await says(".outcome", "Transferred");
    await click("run");
    await click("confirm");
    await says(".live", "Live values");
    await tab.until(has("chart[0]", "lit"));
    assert.equal(await shows("chart[2]", "lit"), false);
    assert.equal(await shows("chart[1]", "enabled"), true);
    assert.equal(await shows("chart[1]", "lit"), false);
    assert.equal(await shows("chart[3]", "enabled"), false);
  });

  test("follows the evolution", async () => {
    await board.setInput(0, true);
    await tab.until(has("chart[2]", "lit"));
    await tab.until(has("chart[2].actions[0]", "lit"));
    assert.equal(await shows("chart[0]", "lit"), false);
    assert.equal(await shows("chart[1]", "lit"), true);
    assert.equal(await shows("chart[1]", "enabled"), false);
    assert.equal(await shows("chart[3]", "enabled"), true);
    await board.setInput(0, false);
    await board.setInput(1, true);
    await tab.until(has("chart[0]", "lit"));
    await tab.until(`!${has("chart[2].actions[0]", "lit")}`);
  });

  test("keeps the values through a selection, and drops them on a change", async () => {
    await tab.click(`.chart g[data-path="chart[2]"]`);
    assert.equal(await shows("chart[0]", "lit"), true);
    await tab.key("Delete");
    await tab.until(`document.querySelectorAll(".chart g.lit, .chart g.enabled").length === 0`);
    await tab.key("z", true);
    await tab.until(has("chart[0]", "lit"));
    // A stopped board still gives the values its run ended with, as on the ladder.
    await click("stop");
    await says(".state", "Stopped");
    assert.deepEqual(tab.complaints, []);
  });
});
