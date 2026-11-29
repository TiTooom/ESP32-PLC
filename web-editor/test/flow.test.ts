// The screens of the page and what moves from one to another, on the web API of the
// firmware run on the PC.
import assert from "node:assert/strict";
import { after, describe, test } from "node:test";
import { Client } from "../src/api/client.ts";
import type { Fetcher, TokenStore } from "../src/api/client.ts";
import { Flow } from "../src/ui/flow.ts";
import type { Screen } from "../src/ui/flow.ts";
import { compilerFound, startBoard } from "./board.ts";
import type { Board } from "./board.ts";

const kPassword = "correct horse";

describe("screens", { skip: !compilerFound && "g++ not found" }, () => {
  const boards: Board[] = [];
  after(() => boards.forEach((board) => board.close()));

  // A page open on a board that the test may cut off, slow down or replace.
  function page(mode?: "new" | "damaged" | "configured") {
    const open = (kind?: "new" | "damaged" | "configured") => {
      const board = startBoard(kind);
      boards.push(board);
      return board;
    };
    const net = {
      board: open(mode),
      cut: false,
      held: null as null | Promise<void>, // answers wait for it
      sent: [] as string[],
      replace(kind?: "new" | "damaged" | "configured") {
        this.board = open(kind);
      },
    };
    const fetcher: Fetcher = async (path, init) => {
      if (net.cut) throw new TypeError("fetch failed");
      net.sent.push(`${init?.method} ${path}`);
      const held = net.held;
      const response = await net.board.fetch(path, init);
      if (held !== null) await held;
      return response;
    };
    let token: string | null = null;
    const tokens: TokenStore = { get: () => token, set: (value) => (token = value) };
    const client = new Client(fetcher, tokens);
    let changes = 0;
    const flow = new Flow(client, () => changes++);
    return { net, flow, client, tokens, changes: () => changes };
  }

  const is = <N extends Screen["name"]>(flow: Flow, name: N) => {
    assert.equal(flow.screen.name, name, JSON.stringify(flow.screen));
    return flow.screen as Screen & { name: N };
  };
  const notice = (flow: Flow) => {
    const screen = flow.screen;
    assert.ok(screen.name === "login" || screen.name === "create", screen.name);
    return screen.notice?.key;
  };

  async function loggedIn() {
    const all = page();
    await all.flow.start();
    await all.flow.create(kPassword, kPassword);
    return all;
  }

  test("a new board asks for a first password, then shows the board", async () => {
    const { flow, changes } = page();
    is(flow, "loading");
    await flow.start();
    is(flow, "create");
    assert.equal(notice(flow), undefined);
    assert.ok(changes() > 0);
    await flow.create(kPassword, kPassword);
    const home = is(flow, "home");
    assert.equal(home.board.name, "Board on the PC");
    assert.equal(home.catalog.length, 9);
    assert.equal(home.status?.state, "STOP");
    assert.equal(home.stale, false);
    assert.equal(flow.busy, false);
  });

  test("a password that cannot be taken is not sent", async () => {
    const { flow, net } = page();
    await flow.start();
    const before = net.sent.length;
    for (const [first, second, key] of [
      ["short", "short", "passwordShort"],
      ["x".repeat(65), "x".repeat(65), "passwordLong"],
      ["abcd\tefgh", "abcd\tefgh", "passwordCharacters"],
      [kPassword, `${kPassword} `, "passwordMismatch"],
    ] as const) {
      await flow.create(first, second);
      assert.equal(notice(flow), key);
    }
    assert.equal(net.sent.length, before);
  });

  test("log out, wrong password, wait, log in", async () => {
    const { flow, net } = await loggedIn();
    await flow.logout();
    is(flow, "login");
    for (let i = 0; i < 5; i++) {
      await flow.login("wrong password");
      assert.equal(notice(flow), "wrongPassword");
    }
    await flow.login(kPassword);
    const screen = is(flow, "login");
    assert.equal(screen.notice?.key, "wait");
    assert.ok(screen.notice!.seconds! > 0);
    net.board.pass(31000);
    await flow.login(kPassword);
    is(flow, "home");
  });

  test("a page loaded again stays logged in", async () => {
    const { client } = await loggedIn();
    const again = new Flow(client, () => {});
    await again.start();
    is(again, "home");
  });

  test("a session that ends leads to the login, and says so", async () => {
    const { flow, net } = await loggedIn();
    net.board.pass(31 * 60 * 1000);
    await flow.tick();
    is(flow, "login");
    assert.equal(notice(flow), "sessionEnded");
  });

  test("a board that does not answer is tried again", async () => {
    const { flow, net } = page();
    net.cut = true;
    await flow.start();
    is(flow, "unreachable");
    await flow.tick();
    is(flow, "unreachable");
    net.cut = false;
    await flow.tick();
    is(flow, "create");
  });

  test("at home, the status is shown as old while the board does not answer", async () => {
    const { flow, net } = await loggedIn();
    net.cut = true;
    await flow.tick();
    assert.equal(is(flow, "home").stale, true);
    assert.equal(is(flow, "home").status?.state, "STOP");
    net.cut = false;
    await flow.tick();
    assert.equal(is(flow, "home").stale, false);
  });

  test("a login without an answer says so and can be tried again", async () => {
    const { flow, net } = await loggedIn();
    await flow.logout();
    net.cut = true;
    await flow.login(kPassword);
    is(flow, "login");
    assert.equal(notice(flow), "unreachable");
    await flow.tick(); // does not clear what was said
    assert.equal(notice(flow), "unreachable");
    net.cut = false;
    await flow.login(kPassword);
    is(flow, "home");
  });

  test("logging out of a board that does not answer still leaves", async () => {
    const { flow, net, tokens } = await loggedIn();
    net.cut = true;
    await flow.logout();
    is(flow, "login");
    assert.equal(tokens.get(), null);
    // The session still lives on the board.
    assert.equal(notice(flow), "logoutUnconfirmed");
  });

  test("logging out of a session that had ended says nothing", async () => {
    const { flow, net } = await loggedIn();
    net.board.pass(31 * 60 * 1000);
    await flow.logout();
    is(flow, "login");
    assert.equal(notice(flow), undefined);
  });

  test("the screens follow the password of the board", async () => {
    const { flow, net } = page("damaged");
    await flow.start();
    is(flow, "damaged");
    net.replace(); // cleared by the button
    await flow.tick();
    is(flow, "create");

    const other = new Client(net.board.fetch, { get: () => null, set: () => {} });
    await other.createPassword(kPassword); // by someone else
    await flow.tick();
    is(flow, "login");
    // The owner of the board must not take it for a slip of their own.
    assert.equal(notice(flow), "passwordExists");
    await flow.tick();
    assert.equal(notice(flow), "passwordExists");

    net.replace();
    await flow.tick();
    is(flow, "create");
    net.replace("damaged");
    await flow.tick();
    is(flow, "damaged");
  });

  test("a password created meanwhile by someone else leads to the login", async () => {
    const { flow, net } = page();
    await flow.start();
    const other = new Client(net.board.fetch, { get: () => null, set: () => {} });
    await other.createPassword(kPassword);
    await flow.create("another password", "another password");
    is(flow, "login");
    assert.equal(notice(flow), "passwordExists");
  });

  test("a board already set up without a password says what to do", async () => {
    const { flow } = page("configured");
    await flow.start();
    await flow.create(kPassword, kPassword);
    assert.equal(notice(flow), "createForbidden");
  });

  test("a board with another version of the API is not used", async () => {
    const client = new Client(
      async () => new Response('{"api":2,"password":"set","loggedIn":false}'),
      { get: () => null, set: () => {} },
    );
    const flow = new Flow(client, () => {});
    await flow.start();
    is(flow, "otherVersion");
  });

  test("one action at a time", async () => {
    const { flow, net } = await loggedIn();
    await flow.logout();
    const before = net.sent.length;
    const first = flow.login(kPassword);
    assert.equal(flow.busy, true);
    await Promise.all([first, flow.login(kPassword), flow.tick()]);
    const logins = net.sent.slice(before).filter((line) => line === "POST /api/login");
    assert.equal(logins.length, 1);
    is(flow, "home");
  });

  test("an answer that arrives after the user moved on is dropped", async () => {
    const { flow, net } = await loggedIn();
    let release = () => {};
    net.held = new Promise((done) => (release = done));
    const late = flow.tick();
    net.held = null;
    await flow.logout();
    release();
    await late;
    is(flow, "login");
  });

  // Each request may go by its own connection: answers do not come in order.
  test("a late answer about the session does not undo a login", async () => {
    const { flow, net, tokens } = await loggedIn();
    await flow.logout();
    let release = () => {};
    net.held = new Promise((done) => (release = done));
    const late = flow.tick();
    net.held = null;
    await flow.login(kPassword);
    release();
    await late;
    assert.notEqual(tokens.get(), null);
    await flow.tick();
    is(flow, "home");
  });

  test("a board that refuses the page is not said to be silent", async () => {
    const sent: string[] = [];
    let refusing = true;
    const client = new Client(
      async (path) => {
        sent.push(path);
        return refusing
          ? new Response('{"error":"forbidden"}', { status: 403 })
          : new Response('{"api":1,"password":"set","loggedIn":false}');
      },
      { get: () => null, set: () => {} },
    );
    const flow = new Flow(client, () => {});
    await flow.start();
    is(flow, "refused");
    await flow.tick(); // asking again would change nothing
    assert.equal(sent.length, 1);
    refusing = false;
    await flow.start(); // by the user
    is(flow, "login");
  });

  test("a board that starts refusing a page at home is said to refuse it", async () => {
    const { flow, net } = await loggedIn();
    const refused = new Response('{"error":"forbidden"}', { status: 403 });
    net.board = { ...net.board, fetch: async () => refused };
    await flow.tick();
    is(flow, "refused");
  });

  test("an answer that cannot be read is not said to be a silence", async () => {
    const client = new Client(async () => new Response("<html>"), {
      get: () => null,
      set: () => {},
    });
    const flow = new Flow(client, () => {});
    await flow.start();
    assert.equal(is(flow, "unreachable").cause, "badAnswer");
  });

  test("a code of error that the page does not know says that the action failed", async () => {
    for (const code of ["constructor", "toString", "__proto__", "new_one"]) {
      const client = new Client(
        async () => new Response(JSON.stringify({ error: code }), { status: 400 }),
        { get: () => null, set: () => {} },
      );
      const flow = new Flow(client, () => {});
      await flow.login(kPassword);
      assert.equal(notice(flow), "failed", code);
    }
  });

  test("an answer asked before the board was worked is dropped", async () => {
    const { flow, net, changes } = await loggedIn();
    let release = () => {};
    net.held = new Promise((done) => (release = done));
    const late = flow.tick();
    flow.invalidate();
    const before = changes();
    release();
    await late;
    assert.equal(changes(), before);
  });

  test("two turns never run together", async () => {
    const { flow, net } = await loggedIn();
    let release = () => {};
    net.held = new Promise((done) => (release = done));
    const before = net.sent.length;
    const both = [flow.tick(), flow.tick()];
    assert.equal(net.sent.length, before + 1);
    release();
    await Promise.all(both);
  });
});
