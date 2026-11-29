// A board on the PC: the web API of the firmware, run by tests/cross/api_runner.cpp.
import { spawn } from "node:child_process";
import { createInterface } from "node:readline";
import { buildNative } from "./native.ts";

export { compilerFound } from "./native.ts";

export interface BoardRequest {
  method: string;
  path: string;
  host?: string; // "192.168.4.1" by default
  origin?: string;
  contentType?: string;
  authorization?: string;
  body?: Uint8Array;
}

export interface BoardReply {
  status: number;
  binary: boolean;
  body: Uint8Array;
}

export interface Board {
  request(request: BoardRequest): Promise<BoardReply>;
  // The same, as the fetch of a page served by the board.
  fetch(path: string, init?: RequestInit): Promise<Response>;
  // Time of the board that passes before the next request.
  pass(ms: number): void;
  // The live channel: its first message, its next frame (null without one, undefined once
  // closed), its end.
  openLive(message: object): Promise<boolean>;
  liveFrame(): Promise<string | null | undefined>;
  closeLive(): Promise<void>;
  setInput(number: number, on: boolean): Promise<void>;
  close(): void;
}

const hex = (value: string | Uint8Array | undefined) =>
  value === undefined || value.length === 0 ? "-" : Buffer.from(value).toString("hex");

// mode: "damaged" for an unreadable password, "configured" for a board already set up.
export function startBoard(mode: "new" | "damaged" | "configured" = "new"): Board {
  const child = spawn(buildNative("api_runner", ["core", "ports", "drivers", "services"]), [mode], {
    stdio: ["pipe", "pipe", "inherit"],
  });
  const waiting: { done: (line: string) => void; failed: (error: Error) => void }[] = [];
  createInterface({ input: child.stdout }).on("line", (line) => waiting.shift()?.done(line));
  child.on("exit", (code) => {
    for (const request of waiting.splice(0)) request.failed(new Error(`board stopped: ${code}`));
  });

  let passed = 0;
  let latest = Date.now();

  function request(asked: BoardRequest): Promise<BoardReply> {
    const now = Date.now();
    const ms = Math.round(passed + now - latest);
    passed = 0;
    latest = now;
    const fields = [
      ms,
      asked.method,
      hex(asked.path),
      hex(asked.host ?? "192.168.4.1"),
      hex(asked.origin),
      hex(asked.contentType),
      hex(asked.authorization),
      hex(asked.body),
    ];
    return new Promise((resolve, failed) => {
      if (child.exitCode !== null) return failed(new Error("board stopped"));
      waiting.push({
        failed,
        done: (line) => {
          const [status, binary, body] = line.split(" ") as [string, string, string];
          resolve({
            status: Number(status),
            binary: binary === "1",
            body: body === "-" ? new Uint8Array() : Uint8Array.from(Buffer.from(body, "hex")),
          });
        },
      });
      child.stdin.write(`${fields.join(" ")}\n`);
    });
  }

  return {
    request,
    async fetch(path, init = {}) {
      const headers = new Headers(init.headers);
      const body = typeof init.body === "string" ? Buffer.from(init.body) : init.body;
      const reply = await request({
        method: init.method ?? "GET",
        path,
        contentType: headers.get("content-type") ?? undefined,
        authorization: headers.get("authorization") ?? undefined,
        body: body as Uint8Array | undefined,
      });
      return new Response(Buffer.from(reply.body), {
        status: reply.status,
        headers: { "content-type": reply.binary ? "application/octet-stream" : "application/json" },
      });
    },
    pass(ms) {
      passed += ms;
    },
    async openLive(message) {
      const body = Buffer.from(JSON.stringify(message));
      const reply = await request({ method: "LIVE", path: "/api/live", body });
      return reply.status === 200;
    },
    async liveFrame() {
      const reply = await request({ method: "FRAME", path: "/api/live" });
      if (reply.status === 410) return undefined;
      return reply.status === 200 ? new TextDecoder().decode(reply.body) : null;
    },
    async closeLive() {
      await request({ method: "UNLIVE", path: "/api/live" });
    },
    async setInput(number, on) {
      const body = Buffer.from(on ? "1" : "0");
      await request({ method: "SET", path: String(number), body });
    },
    close() {
      child.stdin.end();
    },
  };
}
