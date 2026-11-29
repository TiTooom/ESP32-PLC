// The settings of the board on its page, in a real browser.
import assert from "node:assert/strict";
import type { Server } from "node:http";
import { after, before, describe, test } from "node:test";
import { startPreview } from "../scripts/preview.ts";
import { compilerFound, startBoard } from "./board.ts";
import type { Board } from "./board.ts";
import { browserPath, startBrowser } from "./browser.ts";
import type { Tab } from "./browser.ts";

const missing = (!compilerFound && "g++ not found") || (!browserPath && "no browser found");

describe("settings in a browser", { skip: missing }, () => {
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

  const field = (name: string) => `.settings [data-field="${name}"]`;
  const action = (name: string) => `.settings [data-action="${name}"]`;
  const says = (words: string) =>
    tab.until(`document.body.innerText.includes(${JSON.stringify(words)})`);
  const value = (name: string) =>
    tab.read<string>(`document.querySelector('${field(name)}').value`);
  async function fill(name: string, words: string) {
    await tab.click(field(name));
    await tab.read("document.activeElement.select()");
    await tab.type(words);
    await tab.key("Tab");
  }
  async function login(password: string) {
    await tab.until(`document.querySelector("form input[name=password]")`);
    await tab.read(`(() => {
      const form = document.querySelector("form");
      form.elements.namedItem("password").value = ${JSON.stringify(password)};
      form.requestSubmit();
    })()`);
    await tab.until(`document.querySelector(".editor")`);
  }

  // The steps follow one another.
  test("the page of the board shows its settings, without any password", async () => {
    await tab.click(`[data-page="board"]`);
    await tab.until(`document.querySelector('${field("hotspot.ssid")}')`);
    assert.equal(await value("fallbackS"), "30");
    assert.equal(await value("hotspot.password"), "");
    // The board on the PC has no Ethernet.
    assert.equal(
      await tab.read(`document.querySelector('${field("ethernet.enabled")}') === null`),
      true,
    );
    assert.equal(await tab.read(`document.querySelector('${action("save")}').disabled`), true);
  });

  test("a change is saved; the first one ends the session, as announced", async () => {
    await fill("hotspot.ssid", "Workshop");
    await says("Saving ends every session");
    await tab.click(action("save"));
    await says("The board ended every session");
    await login("correct horse");
    await tab.until(`document.querySelector('${field("hotspot.ssid")}')?.value === "Workshop"`);
  });

  // Nothing typed must be left for whoever comes next.
  test("logging out empties every password field", async () => {
    await fill("hotspot.password", "typed not saved");
    await fill("current", "typed too");
    await tab.click(`.board-page .card > button`);
    await tab.until(`document.querySelector("form input[name=password]") && !document.querySelector(".editor")`);
    await login("correct horse");
    await tab.until(`document.querySelector('${field("current")}')`);
    assert.equal(await value("current"), "");
    await tab.until(`document.querySelector('${field("hotspot.password")}')`);
    assert.equal(await value("hotspot.password"), "");
    assert.equal(
      await tab.read(`document.documentElement.outerHTML.includes("typed not saved")`),
      false,
    );
  });

  test("a secret never goes into the markup of the page", async () => {
    await fill("hotspot.password", "a typed secret");
    assert.equal(
      await tab.read(`document.documentElement.outerHTML.includes("a typed secret")`),
      false,
    );
    await tab.click(action("revert"));
    assert.equal(await value("hotspot.password"), "");
  });

  test("the automatic start is confirmed", async () => {
    await tab.click(field("autoStart"));
    await says("outputs");
    await tab.click(action("confirm-start"));
    await says("Saved.");
    assert.equal(await tab.read(`document.querySelector('${field("autoStart")}').checked`), true);
  });

  test("what the board refuses is said, and stays typed", async () => {
    await tab.click(field("wifi.enabled"));
    await tab.click(action("save"));
    await says("The board refuses these settings (wifi: ssid)");
    assert.equal(
      await tab.read(`document.querySelector('${field("wifi.enabled")}').checked`),
      true,
    );
    await tab.click(action("revert"));
  });

  test("the password is changed, then asked for", async () => {
    await fill("current", "correct horse");
    await fill("next", "a new password");
    await fill("repeated", "a new password");
    await tab.click(action("password"));
    await says("Password changed");
    await login("a new password");
  });

  test("nothing is blocked and the page does not fail", async () => {
    if (tab.complaints.some((line) => line.includes("[DOM]"))) {
      console.log(
        await tab.read(`[...document.querySelectorAll("input[type=password]")].map((i) =>
          (i.closest("form") === null ? "no form " : [...i.closest("form").elements]
            .map((e) => e.type + ":" + e.name + ":" + e.autocomplete).join(" ")))`),
      );
    }
    // Requests refused once the session has ended are answers 401.
    const others = tab.complaints.filter((line) => !/status of (401|422)/.test(line));
    assert.deepEqual(others, []);
  });
});
