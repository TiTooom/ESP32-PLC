// The built page in a real browser, served as the board serves it, with the web API of the
// firmware behind.
import assert from "node:assert/strict";
import type { Server } from "node:http";
import { after, before, describe, test } from "node:test";
import { startPreview } from "../scripts/preview.ts";
import { compilerFound, startBoard } from "./board.ts";
import type { Board } from "./board.ts";
import { browserPath, startBrowser } from "./browser.ts";
import type { Tab } from "./browser.ts";

const kPassword = "correct horse";

const missing = (!compilerFound && "g++ not found") || (!browserPath && "no browser found");

describe("page in a browser", { skip: missing }, () => {
  let board: Board;
  let server: Server;
  let tab: Tab;
  let url: string;

  before(async () => {
    board = startBoard();
    server = await startPreview(board, 0);
    url = `http://127.0.0.1:${(server.address() as { port: number }).port}/`;
    tab = await startBrowser("fr-FR");
    await tab.open(url);
  });
  after(async () => {
    await tab?.close();
    server?.closeAllConnections();
    server?.close();
    board?.close();
  });

  const heading = (words: string) =>
    tab.until(`document.querySelector("h2")?.textContent === ${JSON.stringify(words)}`);
  const shows = (words: string) =>
    tab.until(`document.body.innerText.includes(${JSON.stringify(words)})`);
  // Types into the fields of the form, by their name, and sends it.
  const submit = (fields: Record<string, string>) =>
    tab.read(`(() => {
      const form = document.querySelector("form");
      for (const [name, value] of Object.entries(${JSON.stringify(fields)})) {
        form.elements.namedItem(name).value = value;
      }
      form.requestSubmit();
    })()`);
  const press = (words: string) =>
    tab.read(`[...document.querySelectorAll("button")]
      .find((button) => button.textContent === ${JSON.stringify(words)}).click()`);

  // The steps follow one another.
  test("asks for a first password, in the language of the browser", async () => {
    await heading("Choisir le mot de passe administrateur");
    assert.equal(await tab.read("document.documentElement.lang"), "fr");
    assert.equal(await tab.read('document.querySelectorAll("input[type=password]").length'), 2);
  });

  test("keeps what was typed when the language changes", async () => {
    await tab.read(`document.querySelector("input[name=password]").value = "half typed"`);
    await press("English");
    await heading("Choose the administrator password");
    assert.equal(await tab.read("document.documentElement.lang"), "en");
    assert.equal(
      await tab.read(`document.querySelector("input[name=password]").value`),
      "half typed",
    );
  });

  test("says what is wrong with a password", async () => {
    await submit({ password: kPassword, repeated: "something else" });
    await shows("The two passwords differ.");
    assert.equal(await tab.read(`document.querySelector("[role=alert]").textContent`),
      "The two passwords differ.");
    // Left in the fields to be corrected.
    assert.equal(await tab.read(`document.querySelector("input[name=password]").value`), kPassword);
  });

  test("creates the password and shows the board", async () => {
    await submit({ password: kPassword, repeated: kPassword });
    await heading("Board on the PC");
    await shows("Stopped");
    await tab.click(`[data-page="board"]`);
    await shows("factory password");
    // The login is gone; only the settings of the board still ask for passwords.
    assert.equal(
      await tab.read(`[...document.querySelectorAll("input[type=password]")]
        .every((field) => field.closest(".settings") !== null)`),
      true,
    );
    assert.equal(await tab.read("localStorage.getItem('plc.token')"), null);
    assert.match(await tab.read("sessionStorage.getItem('plc.token')"), /^[0-9a-f]{32}$/);
  });

  test("stays logged in and keeps the language when loaded again", async () => {
    await tab.read("window.loadedBefore = true");
    await tab.open(url);
    await tab.until("window.loadedBefore === undefined");
    await heading("Board on the PC");
    assert.equal(await tab.read("document.documentElement.lang"), "en");
  });

  test("logs out, refuses a wrong password, logs in", async () => {
    await press("Log out");
    await heading("Log in");
    assert.equal(await tab.read("sessionStorage.getItem('plc.token')"), null);
    await submit({ password: "wrong password" });
    await shows("Wrong password.");
    await submit({ password: kPassword });
    await heading("Board on the PC");
  });

  test("follows the board on its own", async () => {
    board.pass(31 * 60 * 1000); // the session ends
    await shows("The session has ended.");
    await heading("Log in");
  });

  test("is sent compressed, as the board sends it", async () => {
    const response = await fetch(url);
    assert.equal(response.headers.get("content-encoding"), "gzip");
    assert.match(await response.text(), /^<!doctype html>/);
  });

  test("asks for nothing but the board, and nothing is blocked", async () => {
    for (const asked of tab.requests) {
      assert.ok(asked.startsWith(url) || asked.startsWith("data:"), asked);
    }
    // A refused password and an ended session are answers 401, which a browser notes.
    const others = tab.complaints.filter((line) => !/status of 401/.test(line));
    assert.deepEqual(others, []);
  });

  // The board answers its API only to a page opened by its numeric address.
  test("opened by a name, says to use the address", async () => {
    await tab.open(url.replace("127.0.0.1", "localhost"));
    // Another address for the browser: no language was chosen there.
    await shows("adresse IP");
  });
});
