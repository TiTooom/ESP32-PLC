// Values read from the board while its program runs: what is asked, what it means on the
// drawing, and the channel that brings it.
import assert from "node:assert/strict";
import { describe, test } from "node:test";
import { Live } from "../src/api/live.ts";
import type { LiveSocket } from "../src/api/live.ts";
import { Client } from "../src/api/client.ts";
import { compile } from "../src/compiler/compile.ts";
import { formatValue, powered, reading, watched } from "../src/ladder/watch.ts";
import type { Program, Project } from "../src/model/project.ts";
import { compilerFound, startBoard } from "./board.ts";
import { selfHold } from "./examples.ts";
import { ladder } from "./ladder_program.ts";

const context = { board: { inputs: 2, outputs: 2 } };

function demo(): Project {
  const project = selfHold() as unknown as Project;
  project.board = "pc_board";
  project.variables.push(
    { name: "Speed", type: "REAL", initial: 1.5 },
    { name: "Count", type: "INT", initial: -3 },
  );
  ladder(project.programs[0]!).networks.push({
    logic: {
      kind: "series",
      items: [
        { kind: "compare", op: "<", left: "Count", right: 5 },
        { kind: "compare", op: "<", left: "Speed", right: 2.5 },
      ],
    },
    outputs: [{ kind: "coil", target: "%Q1", when: { kind: "contact", operand: "LampDelay.Q" } }],
  });
  return project;
}

test("asks for what the program shown reads and writes, once each", () => {
  const project = demo();
  const { places } = compile(project, context);
  const list = watched(project.programs[0]!, places);
  assert.deepEqual(
    [...list.operands].sort(),
    ["%q1", "count", "delay", "elapsed", "lamp", "motor", "speed", "start", "stop"],
  );
  assert.equal(list.addresses.length, list.operands.length);
  const address = (name: string) => list.addresses[list.operands.indexOf(name)];
  assert.equal(address("start"), "I0");
  assert.equal(address("motor"), "Q0");
  assert.equal(address("%q1"), "Q1");
  assert.match(address("count")!, /^D\d+$/);
  assert.equal(list.truncated, false);
});

test("no more than the board watches", () => {
  const program: Program = {
    name: "p",
    language: "ladder",
    networks: Array.from({ length: 100 }, (_, i) => ({
      logic: { kind: "contact", operand: `%I${i}` },
      outputs: [{ kind: "coil", target: "%Q0" }],
    })),
  };
  const list = watched(program, new Map());
  assert.equal(list.addresses.length, 64);
  assert.equal(list.truncated, true);
});

test("values take the type of what they are the value of", () => {
  const project = demo();
  const bits = new Int32Array(new Float32Array([2.5]).buffer)[0]!;
  const read = reading(project.variables, ["motor", "speed", "count", "%q1"], [1, bits, -7, 0]);
  assert.equal(read("Motor"), true);
  assert.equal(read("SPEED"), 2.5);
  assert.equal(read("Count"), -7);
  assert.equal(read("%Q1"), false);
  assert.equal(read("Start"), undefined);
  assert.equal(read(12), 12);
  assert.equal(read(true), true);
  assert.equal(read("LampDelay.Q"), undefined);
  assert.equal(formatValue(2.5), "2.5");
  assert.equal(formatValue(true), "TRUE");
  assert.equal(formatValue(1 / 3), "0.333333");
});

test("an element is lit when it lets the power through", () => {
  const read = (values: Record<string, number | boolean>) => (operand: unknown) =>
    typeof operand === "string" ? values[operand] : (operand as number);
  const on = (node: any, values: Record<string, number | boolean>) => powered(node, read(values));
  assert.equal(on({ kind: "contact", operand: "a" }, { a: true }), true);
  assert.equal(on({ kind: "contact", operand: "a" }, { a: false }), false);
  assert.equal(on({ kind: "contact", operand: "a", negated: true }, { a: false }), true);
  // Unknown is never shown as true.
  assert.equal(on({ kind: "contact", operand: "a", negated: true }, {}), false);
  assert.equal(on({ kind: "compare", op: ">=", left: "n", right: 3 }, { n: 3 }), true);
  assert.equal(on({ kind: "compare", op: "<>", left: "n", right: 3 }, { n: 3 }), false);
  assert.equal(on({ kind: "compare", op: "=", left: "n", right: "m" }, { n: 3 }), false);
  assert.equal(on({ kind: "coil", target: "q" }, { q: true }), true);
  assert.equal(on({ kind: "set", target: "q" }, {}), false);
  assert.equal(on({ kind: "block", type: "TON", name: "T", pins: {} }, {}), false);
});

describe("channel", () => {
  class Socket implements LiveSocket {
    sent: string[] = [];
    closed = false;
    onopen: (() => void) | null = null;
    onmessage: ((event: { data: unknown }) => void) | null = null;
    onclose: (() => void) | null = null;
    send(text: string) {
      this.sent.push(text);
    }
    close() {
      this.closed = true;
    }
    frame(values: unknown) {
      this.onmessage?.({ data: JSON.stringify({ view: 1, ms: 5, values }) });
    }
  }

  function channel(token: string | null = "a".repeat(32)) {
    const sockets: Socket[] = [];
    const told: (number[] | null)[] = [];
    let timers: { run: () => void; ms: number; id: number }[] = [];
    let next = 0;
    const live = new Live(
      () => {
        sockets.push(new Socket());
        return sockets.at(-1)!;
      },
      () => token,
      (values) => told.push(values),
      {
        later(run, ms) {
          timers.push({ run, ms, id: ++next });
          return next;
        },
        cancel: (id) => (timers = timers.filter((timer) => timer.id !== id)),
      },
    );
    // Runs the timers due within this time.
    const pass = (ms: number) => {
      for (const timer of timers.filter((t) => t.ms <= ms)) {
        timers = timers.filter((t) => t !== timer);
        timer.run();
      }
    };
    return { live, sockets, told, pass };
  }

  test("opens with the token and the addresses, and gives the values", () => {
    const { live, sockets, told } = channel();
    live.watch(["I0", "Q0"]);
    assert.equal(sockets.length, 1);
    sockets[0]!.onopen!();
    assert.deepEqual(JSON.parse(sockets[0]!.sent[0]!), {
      token: "a".repeat(32),
      watch: "I0 Q0",
    });
    assert.equal(live.state, "waiting");
    sockets[0]!.frame([1, 0]);
    assert.equal(live.state, "on");
    assert.deepEqual(told.at(-1), [1, 0]);
    live.watch(["I0", "Q0"]); // the same
    assert.equal(sockets.length, 1);
    live.watch(["M1"]);
    assert.equal(sockets[0]!.closed, true);
    assert.equal(sockets.length, 2);
    assert.equal(told.at(-1), null);
    live.watch([]);
    assert.equal(sockets[1]!.closed, true);
    assert.equal(live.state, "off");
    assert.equal(sockets.length, 2);
  });

  test("a socket given up says nothing more", () => {
    const { live, sockets, told } = channel();
    live.watch(["I0"]);
    const former = sockets[0]!;
    const { onmessage, onclose } = former;
    live.watch(["I1"]);
    const count = told.length;
    onmessage?.({ data: '{"view":1,"ms":1,"values":[1]}' });
    onclose?.();
    assert.equal(told.length, count);
    assert.equal(sockets.length, 2);
  });

  test("frames that do not answer the request are ignored", () => {
    const { live, sockets, told } = channel();
    live.watch(["I0", "Q0"]);
    sockets[0]!.onopen!();
    const count = told.length;
    for (const data of ["", "{", "null", '{"values":[1]}', '{"values":[1,"0"]}',
      '{"values":[1,0.5]}', 5]) {
      sockets[0]!.onmessage!({ data });
    }
    assert.equal(told.length, count);
  });

  test("values grown old are withdrawn", () => {
    const { live, sockets, told, pass } = channel();
    live.watch(["I0"]);
    sockets[0]!.onopen!();
    sockets[0]!.frame([1]);
    pass(3000);
    assert.equal(told.at(-1), null);
    assert.equal(live.state, "waiting");
  });

  // The board keeps one channel: another page may take it.
  test("a closed channel is tried again a few times, then left to the user", () => {
    const { live, sockets, pass } = channel();
    live.watch(["I0"]);
    for (let i = 0; i < 3; i++) {
      sockets.at(-1)!.onclose!();
      assert.equal(live.state, "waiting");
      pass(10000);
      assert.equal(sockets.length, i + 2);
    }
    sockets.at(-1)!.onclose!();
    assert.equal(live.state, "lost");
    pass(100000);
    assert.equal(sockets.length, 4);
    live.watch(["I0"]); // asked again by a redraw: still lost
    assert.equal(sockets.length, 4);
    live.resume();
    assert.equal(sockets.length, 5);
    sockets.at(-1)!.frame([0]);
    pass(10000); // open long enough: the count starts again
    for (let i = 0; i < 3; i++) {
      sockets.at(-1)!.onclose!();
      pass(10000);
    }
    assert.equal(sockets.length, 8);
    assert.notEqual(live.state, "lost");
  });

  // Two pages take the single channel of the board from one another.
  test("a channel taken away again and again is given up, even if values came", () => {
    const { live, sockets, pass } = channel();
    live.watch(["I0"]);
    for (let i = 0; i < 20 && live.state !== "lost"; i++) {
      sockets.at(-1)!.frame([1]);
      sockets.at(-1)!.onclose!();
      pass(6000);
    }
    assert.equal(live.state, "lost");
    assert.equal(sockets.length, 4);
  });

  test("without a session, a later request opens again", () => {
    let token: string | null = null;
    const sockets: Socket[] = [];
    const live = new Live(
      () => {
        sockets.push(new Socket());
        return sockets.at(-1)!;
      },
      () => token,
      () => {},
      { later: () => 0, cancel: () => {} },
    );
    live.watch(["I0"]);
    assert.equal(live.state, "off");
    token = "a".repeat(32); // logged in again
    live.watch(["I0"]);
    assert.equal(sockets.length, 1);
  });

  test("a channel that cannot open, or without a session, stays quiet", () => {
    const none = channel(null);
    none.live.watch(["I0"]);
    assert.equal(none.sockets.length, 0);
    const failing = new Live(
      () => {
        throw new Error("blocked");
      },
      () => "a".repeat(32),
      () => {},
      { later: () => 0, cancel: () => {} },
    );
    assert.doesNotThrow(() => failing.watch(["I0"]));
    assert.equal(failing.state, "lost");
  });

  test("brings the values of a running program", { skip: !compilerFound }, async () => {
    const board = startBoard();
    try {
      let token: string | null = null;
      const client = new Client(board.fetch, { get: () => token, set: (t) => (token = t) });
      assert.ok((await client.createPassword("correct horse")).ok);
      const project = demo();
      const { binary, places } = compile(project, context);
      assert.ok((await client.putProgram(binary!)).ok);
      assert.ok((await client.run()).ok);
      board.pass(100);
      await client.status();
      const list = watched(project.programs[0]!, places);
      assert.equal(await board.openLive({ token: token!, watch: list.addresses.join(" ") }), true);
      await board.setInput(0, true);
      let frame: number[] | null = null;
      for (let i = 0; i < 20 && frame === null; i++) {
        board.pass(200);
        const text = await board.liveFrame();
        if (typeof text === "string") {
          const values = JSON.parse(text).values as number[];
          if (values[list.operands.indexOf("start")] === 1) frame = values;
        }
      }
      const read = reading(project.variables, list.operands, frame!);
      assert.equal(read("Motor"), true);
      assert.equal(read("Speed"), 1.5);
      assert.equal(read("Count"), -3);
      assert.equal(read("Delay"), 2000);
    } finally {
      board.close();
    }
  });
});
