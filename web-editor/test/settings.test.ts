// The settings of the board as the page changes them, on the web API of the firmware run
// on the PC.
import assert from "node:assert/strict";
import { after, describe, test } from "node:test";
import { Client } from "../src/api/client.ts";
import type { Fetcher } from "../src/api/client.ts";
import { Settings } from "../src/ui/settings.ts";
import type { TextKey } from "../src/ui/text.ts";
import { compile } from "../src/compiler/compile.ts";
import { compilerFound, startBoard } from "./board.ts";
import type { Board } from "./board.ts";
import { selfHold } from "./examples.ts";

const kPassword = "correct horse";

describe("settings", { skip: !compilerFound && "g++ not found" }, () => {
  const boards: Board[] = [];
  after(() => boards.forEach((board) => board.close()));

  async function station() {
    const board = startBoard();
    boards.push(board);
    const sent: { line: string; body?: string }[] = [];
    const unanswered = new Set<string>();
    const fetcher: Fetcher = async (path, init) => {
      sent.push({ line: `${init?.method} ${path}`, body: init?.body as string });
      if (unanswered.has(`${init?.method} ${path}`)) throw new TypeError("fetch failed");
      return board.fetch(path, init);
    };
    const cut = (asked: string) => void unanswered.add(asked);
    let token: string | null = null;
    const client = new Client(fetcher, { get: () => token, set: (t) => (token = t) });
    assert.ok((await client.createPassword(kPassword)).ok);
    const left: TextKey[] = [];
    const settings = new Settings(client, () => {}, (why) => left.push(why));
    await settings.load();
    sent.length = 0;
    const writes = () => sent.filter((one) => !one.line.startsWith("GET"));
    return { board, client, settings, sent, writes, left, cut };
  }

  // A board set up a first time, which ended the session of that change.
  async function configured() {
    const all = await station();
    all.settings.set("hotspot.ssid", "Base");
    await all.settings.save();
    assert.deepEqual(all.left, ["networkChanged"]);
    assert.ok((await all.client.login(kPassword)).ok);
    await all.settings.load();
    all.left.length = 0;
    all.sent.length = 0;
    return all;
  }

  test("reads the settings of the board", async () => {
    const { settings } = await station();
    assert.equal(settings.value("web"), "plant");
    assert.equal(settings.value("fallbackS"), 30);
    assert.equal(settings.value("wifi.enabled"), false);
    assert.equal(settings.value("wifi.password"), ""); // never given by the board
    assert.equal(settings.autoStart, false);
    assert.equal(settings.changed, false);
  });

  test("sends only what was changed, passwords only when typed", async () => {
    const { settings, writes, left } = await configured();
    settings.set("hotspot.ssid", "Workshop");
    settings.set("fallbackS", 45);
    settings.set("fallbackS", 30); // back to what it was
    settings.set("wifi.password", "");
    assert.equal(settings.changed, true);
    await settings.save();
    assert.deepEqual(
      writes().map((one) => [one.line, JSON.parse(one.body!)]),
      [["PUT /api/network", { "hotspot.ssid": "Workshop" }]],
    );
    assert.equal(settings.notice?.key, "saved");
    assert.equal(settings.changed, false);
    assert.equal(settings.value("hotspot.ssid"), "Workshop");
    await settings.save(); // nothing left to send
    assert.equal(writes().length, 1);
    assert.deepEqual(left, []);
  });

  test("a Wi-Fi password is removed only on demand", async () => {
    const { settings, writes } = await configured();
    assert.equal(settings.opens, false);
    settings.openNetwork(true);
    assert.equal(settings.opens, true);
    settings.openNetwork(false);
    assert.equal(settings.changed, false);
    settings.openNetwork(true);
    await settings.save();
    assert.deepEqual(JSON.parse(writes()[0]!.body!), { "wifi.password": "" });
  });

  test("the automatic start is asked for before it is set", async () => {
    const { settings, writes } = await station();
    settings.askStart();
    assert.equal(settings.confirming, true);
    assert.deepEqual(writes(), []);
    settings.cancelStart();
    assert.equal(settings.confirming, false);
    settings.askStart();
    await settings.setAutoStart(true);
    assert.equal(settings.confirming, false);
    assert.equal(settings.autoStart, true);
  });

  test("tells when saving will cut the access point", async () => {
    const { settings } = await configured();
    settings.set("fallbackS", 45);
    assert.equal(settings.rejoins, false);
    settings.set("hotspot.password", "another password");
    assert.equal(settings.rejoins, true);
  });

  test("typed secrets are forgotten once given up or saved", async () => {
    const { settings } = await configured();
    const first = settings.generation;
    settings.set("hotspot.password", "another password");
    assert.equal(settings.generation, first);
    settings.revert();
    assert.notEqual(settings.generation, first);
    const second = settings.generation;
    settings.set("hotspot.password", "another password");
    await settings.save();
    assert.notEqual(settings.generation, second);
    assert.equal(settings.value("hotspot.password"), "");
  });

  test("saved settings that cannot be read back are not just said saved", async () => {
    const { settings, cut } = await configured();
    settings.set("hotspot.ssid", "Gone");
    cut("GET /api/network");
    await settings.save();
    assert.equal(settings.notice?.key, "savedUnread");
  });

  test("a number that is not one is said", async () => {
    const { settings } = await station();
    settings.reject("badNumber");
    assert.equal(settings.notice?.key, "badNumber");
    assert.equal(settings.changed, false);
  });

  test("the changes can be given up", async () => {
    const { settings } = await station();
    settings.set("wifi.ssid", "Plant");
    settings.revert();
    assert.equal(settings.value("wifi.ssid"), "");
    assert.equal(settings.changed, false);
  });

  test("says why the board refuses settings, and keeps what was typed", async () => {
    const { settings } = await station();
    settings.set("wifi.enabled", true); // without a name
    await settings.save();
    assert.equal(settings.notice?.key, "settingsRefused");
    assert.equal(settings.notice?.detail, "wifi: ssid");
    assert.equal(settings.value("wifi.enabled"), true);
    assert.equal(settings.changed, true);
  });

  test("a change of the plant network ends the session, and says it", async () => {
    const { settings, left, client } = await configured();
    settings.set("wifi.enabled", true);
    settings.set("wifi.ssid", "Plant");
    settings.set("wifi.password", "a secret one");
    assert.equal(settings.endsSessions, true);
    await settings.save();
    assert.deepEqual(left, ["networkChanged"]);
    assert.equal(client.bearer(), null);
    const other = await configured();
    other.settings.set("hotspot.ssid", "Only the access point");
    assert.equal(other.settings.endsSessions, false);
  });

  test("the first settings of a board end the session, whatever they are", async () => {
    const { settings, left } = await station();
    assert.equal(settings.endsSessions, false); // nothing to save yet
    settings.set("hotspot.ssid", "First");
    assert.equal(settings.endsSessions, true);
    await settings.save();
    assert.deepEqual(left, ["networkChanged"]);
  });

  test("nothing is written while the program runs", async () => {
    const { settings, client, board } = await station();
    const project = { ...(selfHold() as object), board: "pc_board" };
    const { binary } = compile(project, { board: { inputs: 2, outputs: 2 } });
    assert.ok((await client.putProgram(binary!)).ok);
    assert.ok((await client.run()).ok);
    board.pass(100);
    settings.set("hotspot.ssid", "Later");
    await settings.save();
    assert.equal(settings.notice?.key, "running");
    await settings.setAutoStart(true);
    assert.equal(settings.notice?.key, "running");
    assert.equal(settings.autoStart, false);
  });

  test("chooses whether the program starts with the board", async () => {
    const { settings, writes } = await station();
    await settings.setAutoStart(true);
    assert.equal(settings.autoStart, true);
    assert.deepEqual(writes().map((one) => one.line), ["PUT /api/station"]);
    await settings.load();
    assert.equal(settings.autoStart, true);
  });

  test("changes the password, which ends the session", async () => {
    const { settings, writes, left, client } = await station();
    for (const [current, next, repeated, key] of [
      [kPassword, "short", "short", "passwordShort"],
      [kPassword, "another password", "not the same", "passwordMismatch"],
    ] as const) {
      await settings.changePassword(current, next, repeated);
      assert.equal(settings.notice?.key, key);
    }
    assert.deepEqual(writes(), []);
    await settings.changePassword("wrong password", "another password", "another password");
    assert.equal(settings.notice?.key, "wrongPassword");
    assert.deepEqual(left, []);
    await settings.changePassword(kPassword, "another password", "another password");
    assert.deepEqual(left, ["passwordChanged"]);
    assert.equal(client.bearer(), null);
    assert.ok((await client.login("another password")).ok);
  });

  test("a board that does not answer is said", async () => {
    const client = new Client(
      async () => {
        throw new TypeError("fetch failed");
      },
      { get: () => null, set: () => {} },
    );
    const settings = new Settings(client, () => {}, () => {});
    await settings.load();
    assert.equal(settings.notice?.key, "unreachable");
    assert.equal(settings.loaded, false);
    settings.set("hotspot.ssid", "x");
    assert.equal(settings.changed, false); // nothing to change before the board is read
  });
});
