// The client of the page against the web API of the firmware, run on the PC.
import assert from "node:assert/strict";
import { after, describe, test } from "node:test";
import { checkPassword, Client } from "../src/api/client.ts";
import { kStandardBlocks } from "../src/compiler/catalog.ts";
import type { Fetcher, Result, TokenStore } from "../src/api/client.ts";
import { compilerFound, startBoard } from "./board.ts";
import type { Board } from "./board.ts";

const kPassword = "correct horse";

function memory(initial: string | null = null): TokenStore & { token: string | null } {
  return {
    token: initial,
    get() {
      return this.token;
    },
    set(token) {
      this.token = token;
    },
  };
}

function value<T>(result: Result<T>): T {
  assert.ok(result.ok, JSON.stringify(result));
  return result.value;
}

function error<T>(result: Result<T>): string {
  assert.ok(!result.ok, JSON.stringify(result));
  return result.error;
}

test("a password is judged as the board judges it", () => {
  assert.equal(checkPassword("1234567"), "short");
  assert.equal(checkPassword("12345678"), null);
  assert.equal(checkPassword("é".repeat(4)), null); // 8 bytes
  assert.equal(checkPassword("é".repeat(32)), null);
  assert.equal(checkPassword("é".repeat(33)), "long");
  assert.equal(checkPassword("x".repeat(65)), "long");
  assert.equal(checkPassword("abcd\tefgh"), "characters");
  assert.equal(checkPassword("abcd\u007fefgh"), "characters");
  assert.equal(checkPassword("abcdefgh\ud800"), "characters"); // half of a pair
});

describe("client and board", { skip: !compilerFound && "g++ not found" }, () => {
  const boards: Board[] = [];
  after(() => boards.forEach((board) => board.close()));

  function station(mode?: "new" | "damaged" | "configured") {
    const board = startBoard(mode);
    boards.push(board);
    const tokens = memory();
    return { board, tokens, client: new Client(board.fetch, tokens) };
  }

  test("a new board has no password; creating one logs in", async () => {
    const { client, tokens } = station();
    assert.deepEqual(value(await client.session()), {
      api: 1,
      password: "none",
      loggedIn: false,
    });
    value(await client.createPassword(kPassword));
    assert.match(tokens.token!, /^[0-9a-f]{32}$/);
    assert.deepEqual(value(await client.session()), {
      api: 1,
      password: "set",
      loggedIn: true,
    });
    assert.equal(error(await client.createPassword(kPassword)), "password_exists");
  });

  test("the board and its status are read once logged in", async () => {
    const { client } = station();
    assert.equal(error(await client.status()), "not_logged_in");
    value(await client.createPassword(kPassword));
    const board = value(await client.board());
    assert.deepEqual(board, {
      id: "pc_board",
      unit: "00000000000a",
      name: "Board on the PC",
      verified: false,
      inputs: ["DI1", "DI2"],
      outputs: ["RO1", "RO2"],
      ethernet: false,
      wifi: true,
    });
    assert.deepEqual(value(await client.catalog()), kStandardBlocks);
    const status = value(await client.status());
    assert.equal(status.state, "STOP");
    assert.deepEqual(status.program, { present: false, crc: 0 });
    assert.equal(status.network.factoryHotspotPassword, true);
    assert.equal(status.network.configured, false);
    assert.equal(status.inputs, "00");
  });

  test("logging out ends the session, logging in opens another", async () => {
    const { client, tokens, board } = station();
    value(await client.createPassword(kPassword));
    const first = tokens.token!;
    value(await client.logout());
    assert.equal(tokens.token, null);
    assert.equal(error(await new Client(board.fetch, memory(first)).status()),
      "not_logged_in");
    assert.equal(error(await client.login("wrong password")), "wrong_password");
    assert.equal(tokens.token, null);
    value(await client.login(kPassword));
    assert.notEqual(tokens.token, first);
    value(await client.status());
  });

  test("a password with quotes, accents and symbols reaches the board whole", async () => {
    const { client } = station();
    const password = 'a"b\\c/d é€ 😀 {}';
    value(await client.createPassword(password));
    value(await client.logout());
    assert.equal(error(await client.login(password.slice(0, -1))), "wrong_password");
    value(await client.login(password));
  });

  test("too many wrong passwords: the wait is told", async () => {
    const { client, board } = station();
    value(await client.createPassword(kPassword));
    value(await client.logout());
    for (let i = 0; i < 5; i++) {
      assert.equal(error(await client.login("wrong password")), "wrong_password");
    }
    const refused = await client.login(kPassword);
    assert.ok(!refused.ok);
    assert.equal(refused.error, "wait");
    assert.ok(refused.waitS! > 0 && refused.waitS! <= 30, String(refused.waitS));
    board.pass(31000);
    value(await client.login(kPassword));
  });

  test("a session that ended is forgotten", async () => {
    const { client, tokens, board } = station();
    value(await client.createPassword(kPassword));
    board.pass(31 * 60 * 1000);
    assert.equal(error(await client.status()), "not_logged_in");
    assert.equal(tokens.token, null);
  });

  test("a board with an unreadable password, or already set up", async () => {
    assert.equal(value(await station("damaged").client.session()).password, "damaged");
    assert.equal(error(await station("damaged").client.login(kPassword)), "damaged");
    assert.equal(error(await station("configured").client.createPassword(kPassword)),
      "forbidden");
    assert.equal(error(await station().client.login(kPassword)), "no_password");
  });

  test("what the board refuses before any route", async () => {
    const { board } = station();
    const reply = await board.request({ method: "GET", path: "/api/session", host: "plc.local" });
    assert.equal(reply.status, 403);
  });
});

describe("client and a bad network", () => {
  const answering = (status: number, body: string): Fetcher => async () =>
    new Response(body, { status });

  test("no answer at all", async () => {
    const client = new Client(async () => {
      throw new TypeError("fetch failed");
    }, memory());
    assert.equal(error(await client.session()), "unreachable");
  });

  test("an answer that never comes is given up", async () => {
    const client = new Client(
      (_path, init) =>
        new Promise((_resolve, reject) => {
          init!.signal!.addEventListener("abort", () => reject(new Error("aborted")));
        }),
      memory(),
      20,
    );
    // Keeps Node waiting: the timer of the client alone would not.
    const alive = setTimeout(() => {}, 5000);
    assert.equal(error(await client.session()), "unreachable");
    clearTimeout(alive);
  });

  test("answers that are not those of a board", async () => {
    for (const body of [
      "",
      "<html>",
      "null",
      "[]",
      "{}",
      '{"api":"1","password":"set","loggedIn":false}',
      '{"api":1,"password":"maybe","loggedIn":false}',
    ]) {
      const client = new Client(answering(200, body), memory());
      assert.equal(error(await client.session()), "badAnswer", body);
    }
    assert.equal(error(await new Client(answering(500, "oops"), memory()).session()),
      "badAnswer");
    for (const token of ["", "abc", `${"a".repeat(31)}\n`, "Z".repeat(32), 5]) {
      const tokens = memory();
      const client = new Client(answering(200, JSON.stringify({ token })), tokens);
      assert.equal(error(await client.login(kPassword)), "badAnswer", String(token));
      assert.equal(tokens.token, null);
    }
    for (const body of ["{}", '{"state":"RUN"}', '{"blocks":[null]}', '{"blocks":3}']) {
      const client = new Client(answering(200, body), memory("a".repeat(32)));
      assert.equal(error(await client.status()), "badAnswer", body);
      assert.equal(error(await client.board()), "badAnswer", body);
      assert.equal(error(await client.catalog()), "badAnswer", body);
    }
  });

  test("a token that cannot be one is never sent", async () => {
    const sent: (string | null)[] = [];
    const client = new Client(async (_path, init) => {
      sent.push(new Headers(init!.headers).get("authorization"));
      return new Response("{}");
    }, memory("not a token"));
    await client.session();
    assert.deepEqual(sent, [null]);
  });
});
