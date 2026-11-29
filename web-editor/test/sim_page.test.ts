// The simulation in a real browser: a program run without the board, its inputs clicked,
// its drawing lit.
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
    [input("Start", 0), input("Stop", 1), output("Motor", 0), output("Lamp", 1)],
    {
      name: "Hold",
      language: "ladder",
      networks: [
        {
          logic: {
            kind: "series",
            items: [
              {
                kind: "parallel",
                branches: [
                  { kind: "contact", operand: "Start" },
                  { kind: "contact", operand: "Motor" },
                ],
              },
              { kind: "contact", operand: "Stop", negated: true },
            ],
          },
          outputs: [{ kind: "coil", target: "Motor" }],
        },
      ],
    },
    grafcet(
      "Cycle",
      first(0),
      when("Motor"),
      step(1, during("Lamp")),
      when("300ms/X1"),
      jump(0),
    ),
  ),
  board: "pc_board",
};

describe("simulation in a browser", { skip: missing }, () => {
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
  const input_ = (number: number) => `[data-sim-input="${number}"]`;
  const lamp = (number: number) =>
    `document.querySelector('[data-sim-output="${number}"]').classList.contains("on")`;
  const lit = (path: string) =>
    `document.querySelector('[data-network="0"] g[data-path="${path}"]').classList.contains("lit")`;
  const step_ = (path: string) =>
    `document.querySelector('.chart g[data-path="${path}"]').classList.contains("lit")`;
  const says = (selector: string, words: string) =>
    tab.until(
      `document.querySelector(${JSON.stringify(selector)})?.textContent.includes(${JSON.stringify(words)})`,
    );
  const exists = (selector: string) =>
    tab.read<boolean>(`document.querySelector(${JSON.stringify(selector)}) !== null`);

  // The steps follow one another.
  test("opens a panel with the points of the board, named", async () => {
    assert.equal(await exists(".sim"), false);
    await click("simulate");
    await says(".sim", "nothing goes to the board");
    await says(input_(0), "Start");
    await says('[data-sim-output="0"]', "Motor");
    assert.equal(await exists(input_(1)), true);
    assert.equal(await exists(input_(2)), false);
    assert.equal(await tab.read(lamp(0)), false);
  });

  test("runs the program on inputs set by hand, and lights the drawing", async () => {
    await click("sim-run");
    await tab.until(lit("logic.items[1]"));
    await tab.click(input_(0));
    await tab.until(lamp(0));
    await tab.until(lit("outputs[0]"));
    await tab.click(input_(0));
    await tab.until(`!${lit("logic.items[0].branches[0]")}`);
    assert.equal(await tab.read(lamp(0)), true); // holds itself
  });

  test("goes on while another program is looked at: the chart moves", async () => {
    await tab.click(`[data-program="1"] button`);
    await tab.until(step_("chart[2]"));
    await tab.until(lamp(1));
    await tab.until(step_("chart[0]"));
    await tab.click(input_(1));
    await tab.until(`!${lamp(0)}`);
    await tab.until(`!${lamp(1)}`);
    await tab.click(input_(1));
    await tab.click(`[data-program="0"] button`);
  });

  test("pauses, goes one scan at a time and starts again", async () => {
    await click("sim-run"); // pause
    const time = () => tab.read<string>(`document.querySelector(".sim .time").textContent`);
    const held = await time();
    await tab.click(input_(0));
    await new Promise((done) => setTimeout(done, 400));
    assert.equal(await time(), held);
    assert.equal(await tab.read(lamp(0)), false);
    await click("sim-step");
    assert.equal(await tab.read(lamp(0)), true);
    assert.notEqual(await time(), held);
    await click("sim-restart");
    assert.equal(await tab.read(lamp(0)), false);
    await says(".sim .time", "0.00 s");
    assert.equal(await tab.read(lit("logic.items[1]")), false);
  });

  test("starts a changed program from the beginning, and waits for a wrong one", async () => {
    await click("sim-step");
    await tab.click(action("add-network"));
    await says(".sim", "Correct the errors first");
    await click("undo");
    await tab.until(`!document.querySelector(".sim").textContent.includes("Correct")`);
    await click("sim-step");
    assert.equal(await tab.read(lamp(0)), true);
  });

  test("leaves the board alone, and closes", async () => {
    await says(".state", "Stopped");
    await says(".sync", "No program on the board");
    await click("sim-run");
    await click("simulate");
    assert.equal(await exists(".sim"), false);
    await tab.until(`document.querySelectorAll("g.box.lit").length === 0`);
    assert.equal(tab.requests.some((address) => address.includes("/api/live")), false);
    assert.deepEqual(tab.complaints, []);
  });
});
