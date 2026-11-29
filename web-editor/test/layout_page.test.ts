// The room the editor takes in a real browser: the drawings fill their page.
import assert from "node:assert/strict";
import type { Server } from "node:http";
import { after, before, describe, test } from "node:test";
import { startPreview } from "../scripts/preview.ts";
import { startBoard } from "./board.ts";
import type { Board } from "./board.ts";
import { browserPath, startBrowser } from "./browser.ts";
import type { Tab } from "./browser.ts";
import {
  choice,
  during,
  first,
  grafcet,
  jump,
  output,
  projectOf,
  step,
  when,
} from "./charts.ts";
import { compilerFound } from "./engine.ts";

const missing = (!compilerFound && "g++ not found") || (!browserPath && "no browser found");

const kDraft = "plc.draft.pc_board.00000000000a";

const project = {
  ...projectOf(
    [output("Motor", 0), output("Lamp", 1)],
    {
      name: "Main",
      language: "ladder",
      networks: [
        {
          logic: { kind: "contact", operand: "%I0" },
          outputs: [{ kind: "coil", target: "Motor" }],
        },
      ],
    },
    grafcet("Cycle", first(0, during("Lamp")), when("TRUE"), jump(0)),
    // Wider than the page.
    grafcet(
      "Wide",
      first(100),
      when("TRUE"),
      choice(
        ...Array.from({ length: 14 }, (_, i) => [
          when("TRUE"),
          step(101 + i),
        ]),
      ),
      when("TRUE"),
      jump(100),
    ),
  ),
  board: "pc_board",
};

interface Side {
  left: number;
  right: number;
  width: number;
}

describe("the room of the editor in a browser", { skip: missing }, () => {
  let board: Board;
  let server: Server;
  let tab: Tab;

  before(async () => {
    board = startBoard();
    server = await startPreview(board, 0);
    tab = await startBrowser("en-US");
    await tab.size(1600, 900);
    await tab.open(`http://127.0.0.1:${(server.address() as { port: number }).port}/`);
    await tab.until(`document.querySelector("input[name=repeated]")`);
    await tab.read(`(() => {
      localStorage.setItem("${kDraft}", ${JSON.stringify(JSON.stringify(project))});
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

  const side = (selector: string) =>
    tab.read<Side>(`(() => {
      const box = document.querySelector(${JSON.stringify(selector)}).getBoundingClientRect();
      return { left: box.left, right: box.right, width: box.width };
    })()`);
  // True once a drawing of a network reaches the right of its line, without going past.
  const filled = `(() => {
    const body = document.querySelector(".rung .body");
    const drawn = body.querySelector("svg").getBoundingClientRect();
    const free = body.getBoundingClientRect().right - drawn.right;
    return free >= 0 && free < 30 && body.scrollWidth <= body.clientWidth;
  })()`;

  // The steps follow one another.
  test("the list on the left is wide", async () => {
    assert.equal((await side(".tree")).width, 416);
  });

  test("a network takes the width of the page, and follows it", async () => {
    await tab.until(filled);
    const wide = (await side(".rung svg")).width;
    assert.ok(wide > 1000, String(wide));
    await tab.size(1200, 800);
    await tab.until(filled);
    assert.ok((await side(".rung svg")).width < wide - 200);
    await tab.size(1600, 900);
    await tab.until(filled);
  });

  test("and is as wide when the page is come back to", async () => {
    await tab.click(`[data-page="board"]`);
    await tab.click(`[data-program="0"] button`);
    // At once: the drawing waits for no change of size.
    assert.equal(await tab.read(filled), true);
    await tab.click(`[data-page="board"]`);
    await tab.size(1300, 900);
    await tab.click(`[data-program="0"] button`);
    assert.equal(await tab.read(filled), true);
    await tab.size(1600, 900);
    await tab.until(filled);
  });

  test("the form of a coil at the far right stays in the page", async () => {
    await tab.doubleClick(`.rung g.box[data-path="outputs[0]"]`);
    const form = await side(".popover");
    assert.ok(form.right <= (await side(".rung .body")).right, JSON.stringify(form));
    await tab.key("Escape");
  });

  test("a chart stands in the middle of the page, drawn larger", async () => {
    await tab.click(`[data-program="1"] button`);
    const drawn = await side(".chart svg");
    const own = await tab.read<number>(
      `document.querySelector(".chart svg").viewBox.baseVal.width`,
    );
    assert.equal(Math.round(drawn.width), Math.round(own * 1.5));
    const page = await side(".chart");
    const [before, after] = [drawn.left - page.left, page.right - drawn.right];
    assert.ok(Math.abs(before - after) < 4, `${before} ${after}`);
    // The form opens by its part.
    await tab.doubleClick(`.chart g.box[data-path="chart[0]"]`);
    const part = await side(`.chart g.box[data-path="chart[0]"]`);
    assert.ok(Math.abs((await side(".popover")).left - part.left) < 12);
    await tab.key("Escape");
  });

  test("the form of a part at the far right of a wide chart stays in it", async () => {
    await tab.click(`[data-program="2"] button`);
    const last = `.chart g.box[data-path="chart[2].branches[13][1]"]`;
    await tab.doubleClick(last);
    const form = await side(".popover");
    assert.ok(form.right <= (await side(".chart svg")).right + 1, JSON.stringify(form));
    await tab.key("Escape");
    assert.deepEqual(tab.complaints, []);
  });
});
