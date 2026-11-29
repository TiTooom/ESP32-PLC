// What the editor does with the board: transfer, run, stop, read back. On the web API and
// the engine of the firmware, run on the PC.
import assert from "node:assert/strict";
import { randomBytes } from "node:crypto";
import { after, describe, test } from "node:test";
import { Client } from "../src/api/client.ts";
import type { Fetcher } from "../src/api/client.ts";
import { kStandardBlocks } from "../src/compiler/catalog.ts";
import { newProject } from "../src/ladder/draft.ts";
import { compile } from "../src/compiler/compile.ts";
import { Editor } from "../src/ladder/editor.ts";
import { Online } from "../src/ladder/online.ts";
import { packProject } from "../src/model/project_file.ts";
import type { Project } from "../src/model/project.ts";
import { compilerFound, startBoard } from "./board.ts";
import type { Board } from "./board.ts";
import { selfHold } from "./examples.ts";
import { ladder } from "./ladder_program.ts";

const program = (): Project => ({ ...(selfHold() as any), board: "pc_board" });
const context = { board: { inputs: 2, outputs: 2 }, blocks: kStandardBlocks };

describe("editor and board", { skip: !compilerFound && "g++ not found" }, () => {
  const boards: Board[] = [];
  after(() => boards.forEach((board) => board.close()));

  // A logged in page. instead: answers that replace those of the board, by "GET /path".
  async function station(project: Project = program()) {
    const board = startBoard();
    boards.push(board);
    const sent: string[] = [];
    const instead = new Map<string, () => Response>();
    const net = { cut: false };
    const waiting = new Map<string, Promise<void>>(); // answers held back
    const lost = new Set<string>(); // requests done whose answer never comes
    const fetcher: Fetcher = async (path, init) => {
      if (net.cut) throw new TypeError("fetch failed");
      const asked = `${init?.method} ${path}`;
      sent.push(asked);
      const answer = instead.get(asked)?.() ?? (await board.fetch(path, init));
      await waiting.get(asked);
      if (lost.delete(asked)) throw new TypeError("fetch failed");
      return answer;
    };
    const held = (asked: string) => {
      let release = () => {};
      waiting.set(asked, new Promise((done) => (release = done)));
      return () => release();
    };
    const lose = (asked: string) => void lost.add(asked);
    let token: string | null = null;
    const client = new Client(fetcher, { get: () => token, set: (next) => (token = next) });
    assert.ok((await client.createPassword("correct horse")).ok);
    const info = await client.board();
    assert.ok(info.ok);
    const edited = new Editor(project, context, () => {});
    let changes = 0;
    const online = new Online(client, edited, info.value, () => changes++, async (ms) =>
      board.pass(ms),
    );
    await online.refresh();
    sent.length = 0;
    const writes = () => sent.filter((line) => /^(PUT|POST)/.test(line));
    const parts = { board, client, edited, online, net, sent, writes, instead, held, lose };
    return { ...parts, changes: () => changes };
  }

  const notice = (online: Online) => online.notice?.key;
  async function proceed(online: Online, action: "transfer" | "run" | "load") {
    online.ask(action);
    assert.equal(online.pending, action);
    await online.confirm();
    assert.equal(online.pending, null);
    assert.equal(online.busy, false);
  }

  test("transfers the program and its project, and knows they match", async () => {
    const { online, client, writes, changes } = await station();
    assert.equal(online.sync, "none");
    await proceed(online, "transfer");
    assert.equal(notice(online), "transferred");
    assert.deepEqual(writes(), ["PUT /api/program", "PUT /api/project"]);
    assert.equal(online.sync, "same");
    assert.equal(online.status?.program.present, true);
    assert.equal(online.status?.state, "STOP");
    const kept = await client.getProject();
    assert.ok(kept.ok);
    assert.deepEqual([...kept.value], [...(await packProject(program()))]);
    assert.ok(changes() > 0);
  });

  test("a change of the project is told apart from the program of the board", async () => {
    const { online, edited } = await station();
    await proceed(online, "transfer");
    edited.commentNetwork(0, "changed");
    assert.equal(online.sync, "differs");
    edited.undo();
    assert.equal(online.sync, "same");
    edited.addNetwork(); // does not compile
    assert.equal(online.sync, "differs");
  });

  test("nothing is sent while the program has errors", async () => {
    const { online, edited, writes } = await station(newProject("pc_board"));
    assert.ok(edited.errors().length > 0);
    await proceed(online, "transfer");
    assert.equal(notice(online), "fixErrors");
    assert.deepEqual(writes(), []);
  });

  test("runs and stops the program", async () => {
    const { online, writes } = await station();
    await proceed(online, "transfer");
    await proceed(online, "run");
    assert.equal(online.status?.state, "RUN");
    assert.equal(online.notice, null);
    await online.stop();
    assert.equal(online.status?.state, "STOP");
    assert.deepEqual(writes().slice(2), ["POST /api/run", "POST /api/stop"]);
  });

  test("a running program is stopped before the transfer, and left stopped", async () => {
    const { online, edited, writes } = await station();
    await proceed(online, "transfer");
    await proceed(online, "run");
    edited.commentNetwork(0, "second");
    await proceed(online, "transfer");
    assert.equal(notice(online), "transferred");
    assert.deepEqual(writes().slice(3), [
      "POST /api/stop",
      "PUT /api/program",
      "PUT /api/project",
    ]);
    assert.equal(online.status?.state, "STOP");
    assert.equal(online.sync, "same");
  });

  test("a board that does not stop receives nothing", async () => {
    const { online, instead, writes, client } = await station();
    await proceed(online, "transfer");
    await proceed(online, "run");
    const running = await (await new Response(JSON.stringify((await client.status()) as any))).text();
    assert.ok(running.includes("RUN"));
    instead.set("POST /api/stop", () => new Response("{}", { status: 202 }));
    const before = writes().length;
    await proceed(online, "transfer");
    assert.equal(notice(online), "notStopped");
    assert.deepEqual(writes().slice(before), ["POST /api/stop"]);
  });

  test("a program too slow for the board is told what to do", async () => {
    const { online, instead } = await station();
    const reason = "program too slow for the scan period";
    instead.set(
      "PUT /api/program",
      () => new Response(`{"error":"refused","reason":"${reason}","position":0}`, { status: 422 }),
    );
    await proceed(online, "transfer");
    assert.equal(notice(online), "programSlow");
  });

  test("a program that the board refuses leaves the project of the board alone", async () => {
    const { online, instead, writes } = await station();
    instead.set(
      "PUT /api/program",
      () => new Response('{"error":"refused","reason":"too slow","position":3}', { status: 422 }),
    );
    await proceed(online, "transfer");
    assert.equal(notice(online), "programRefused");
    assert.equal(online.notice?.detail, "too slow");
    assert.deepEqual(writes(), ["PUT /api/program"]);
  });

  test("a project that cannot be saved is said, the program being there", async () => {
    const { online, instead } = await station();
    instead.set(
      "PUT /api/project",
      () => new Response('{"error":"write_failed"}', { status: 500 }),
    );
    await proceed(online, "transfer");
    assert.equal(notice(online), "projectNotSaved");
    assert.equal(online.notice?.bad, true);
    assert.equal(online.status?.program.present, true);
  });

  test("a project too large for the board stops the transfer before it starts", async () => {
    const large = program();
    ladder(large.programs[0]!).networks = Array.from({ length: 120 }, () => ({
      ...ladder(large.programs[0]!).networks[0]!,
      logic: { kind: "contact", operand: "Start" } as const,
      comment: randomBytes(600).toString("base64"),
    }));
    const { online, writes } = await station(large);
    await proceed(online, "transfer");
    assert.equal(notice(online), "projectTooLarge");
    assert.deepEqual(writes(), []);
  });

  test("reads the project of the board, which can be taken back", async () => {
    const first = await station();
    await proceed(first.online, "transfer");
    const other = new Editor(newProject("pc_board"), context, () => {});
    const info = await first.client.board();
    assert.ok(info.ok);
    const online = new Online(first.client, other, info.value, () => {});
    await proceed(online, "load");
    assert.equal(notice(online), "loaded");
    assert.deepEqual(other.project, program());
    assert.equal(online.sync, "same");
    other.undo();
    assert.deepEqual(other.project, newProject("pc_board"));
  });

  test("says why the board gives no project", async () => {
    const { online, client, edited } = await station();
    await proceed(online, "load");
    assert.equal(notice(online), "noProject");
    for (const [bytes, key] of [
      [new TextEncoder().encode("not a project"), "projectUnreadable"],
      [await packProject({ ...program(), board: "another_board" }), "otherBoard"],
    ] as const) {
      assert.ok((await client.putProject(bytes)).ok);
      const before = edited.project;
      await proceed(online, "load");
      assert.equal(notice(online), key);
      assert.equal(edited.project, before);
    }
  });

  // As after a transfer cut between the two.
  test("says when the project of the board is not that of its program", async () => {
    const { online, client } = await station();
    await proceed(online, "transfer");
    const other = program();
    other.name = "Older";
    assert.ok((await client.putProject(await packProject(other))).ok);
    await proceed(online, "load");
    assert.equal(notice(online), "projectNotOfProgram");
    assert.equal(online.notice?.bad, true);
    assert.equal(online.sync, "differs");
  });

  test("a board that does not answer is said, and the page goes on", async () => {
    const { online, net } = await station();
    net.cut = true;
    for (const action of ["transfer", "run", "load"] as const) {
      await proceed(online, action);
      assert.equal(notice(online), "unreachable", action);
    }
    await online.stop();
    assert.equal(notice(online), "unreachable");
  });

  test("an action is confirmed, and one at a time", async () => {
    const { online, writes } = await station();
    online.ask("transfer");
    online.cancel();
    await online.confirm();
    assert.deepEqual(writes(), []);
    online.ask("transfer");
    const first = online.confirm();
    assert.equal(online.busy, true);
    online.ask("run");
    assert.equal(online.pending, null);
    await Promise.all([first, online.confirm()]);
    assert.deepEqual(writes(), ["PUT /api/program", "PUT /api/project"]);
  });

  // Whatever the page is doing, a stop must leave at once.
  test("a stop is sent during another action, whose result is dropped", async () => {
    const { online, edited, held, writes } = await station();
    await proceed(online, "transfer");
    await proceed(online, "run");
    const before = edited.project;
    // The board is slow to give its project.
    const release = held("GET /api/project");
    online.ask("load");
    const loading = online.confirm();
    assert.equal(online.can("stop"), true);
    const sent = writes().length;
    await online.stop();
    assert.deepEqual(writes().slice(sent), ["POST /api/stop"]);
    assert.equal(online.status?.state, "STOP");
    assert.equal(online.busy, false);
    release();
    await loading;
    assert.equal(edited.project, before);
    assert.equal(online.notice, null);
    assert.equal(online.busy, false);
  });

  test("a stop that crosses a start wins", async () => {
    const { online, instead, writes } = await station();
    await proceed(online, "transfer");
    await proceed(online, "run");
    let stops = 0;
    const running = JSON.stringify({ ...online.status, network: online.status!.network });
    // The first stop is lost on its way: the board is still seen running.
    instead.set("POST /api/stop", () => {
      if (++stops > 1) instead.delete("GET /api/status");
      if (stops > 1) instead.delete("POST /api/stop");
      return new Response("{}", { status: 202 });
    });
    instead.set("GET /api/status", () => new Response(running));
    await online.stop();
    assert.ok(writes().filter((line) => line === "POST /api/stop").length >= 2);
  });

  test("a board changed between the question and the answer is not acted on", async () => {
    const { board, online, client, writes } = await station();
    await proceed(online, "transfer");
    online.ask("run");
    // Another page sends another program meanwhile.
    const other = program();
    other.name = "Other";
    const { binary } = compile(other, context);
    assert.ok((await client.putProgram(binary!)).ok);
    board.pass(100); // its next scans
    const before = writes().length;
    await online.confirm();
    assert.equal(notice(online), "boardChanged");
    assert.deepEqual(writes().slice(before), []);

    await proceed(online, "run");
    await online.stop();
    online.ask("transfer"); // said: the board is stopped
    assert.ok((await client.run()).ok);
    board.pass(100);
    const sent = writes().length;
    await online.confirm();
    assert.equal(notice(online), "boardChanged");
    assert.deepEqual(writes().slice(sent), []);
  });

  // What the page read just before may no longer hold when its request arrives.
  test("a start names its program: the board refuses it for another", async () => {
    const { board, online, client, instead, writes } = await station();
    await proceed(online, "transfer");
    online.ask("run");
    const former = await client.status();
    assert.ok(former.ok);
    const other = program();
    other.name = "Other";
    assert.ok((await client.putProgram(compile(other, context).binary!)).ok);
    board.pass(100);
    // The page still reads the former status.
    instead.set("GET /api/status", () => new Response(JSON.stringify(former.value)));
    const before = writes().length;
    await online.confirm();
    assert.deepEqual(writes().slice(before), ["POST /api/run"]);
    assert.equal(notice(online), "boardChanged");
    instead.clear();
    await online.refresh();
    assert.equal(online.status?.state, "STOP");
  });

  test("a transfer whose answer was lost is checked on the board", async () => {
    const { online, board, instead, lose } = await station();
    lose("PUT /api/program");
    await proceed(online, "transfer");
    assert.equal(notice(online), "transferred");
    assert.equal(online.sync, "same");
    assert.ok(board !== undefined && instead.size === 0);
  });

  test("an old status does not come back over a newer one", async () => {
    const { online } = await station();
    const old = online.status!;
    online.see(old);
    await proceed(online, "transfer");
    online.see(old); // drawn again with what was seen before
    assert.equal(online.status?.program.present, true);
  });

  test("tells when it has acted, so that older answers are dropped", async () => {
    const { client, edited } = await station();
    const info = await client.board();
    assert.ok(info.ok);
    let acted = 0;
    const online = new Online(client, edited, info.value, () => {}, async () => {},
      () => acted++);
    await online.stop();
    assert.ok(acted >= 2); // before and after
  });

  test("nothing can be asked that the state of the board forbids", async () => {
    const { online } = await station();
    assert.equal(online.can("run"), false); // no program
    assert.equal(online.can("stop"), false);
    assert.equal(online.can("acknowledge"), false);
    await proceed(online, "transfer");
    assert.equal(online.can("run"), true);
    await proceed(online, "run");
    assert.equal(online.can("run"), false);
    assert.equal(online.can("stop"), true);
    online.see(null);
    assert.equal(online.can("run"), false);
    assert.equal(online.can("stop"), true, "stopping is always offered when in doubt");
  });
});
