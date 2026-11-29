// Tries the page on the PC: serves it as the board would, with the web API of the firmware
// behind. Nothing is kept from one run to the next.
//
//   npm run preview [port]
import { createHash } from "node:crypto";
import { createServer } from "node:http";
import type { IncomingMessage, Server } from "node:http";
import type { Duplex } from "node:stream";
import { gzipSync } from "node:zlib";
import { compilerFound, startBoard } from "../test/board.ts";
import type { Board } from "../test/board.ts";
import { buildPage } from "./page.ts";

const kMaxBody = 32768;

// Serves on this PC only. port: 0 for any free one.
export async function startPreview(board: Board, port: number): Promise<Server> {
  const page = await buildPage();
  const compressed = gzipSync(page.html);
  const server = createServer(async (request, response) => {
    try {
      const path = (request.url ?? "/").split("?")[0]!;
      if (request.method === "GET" && path === "/") {
        response.writeHead(200, {
          "Content-Type": "text/html; charset=utf-8",
          "Content-Encoding": "gzip",
          "Content-Security-Policy": page.policy,
          "Cache-Control": "no-store",
          "X-Content-Type-Options": "nosniff",
          "X-Frame-Options": "DENY",
          "Referrer-Policy": "no-referrer",
        });
        response.end(compressed);
        return;
      }
      if (!path.startsWith("/api/")) {
        response.writeHead(404).end();
        return;
      }
      const parts: Buffer[] = [];
      let size = 0;
      for await (const part of request) {
        size += (part as Buffer).length;
        if (size > kMaxBody) {
          response.writeHead(413).end('{"error":"too_large"}');
          return;
        }
        parts.push(part as Buffer);
      }
      const reply = await board.request({
        method: request.method ?? "GET",
        path,
        host: request.headers.host ?? "",
        origin: request.headers.origin,
        contentType: request.headers["content-type"],
        authorization: request.headers.authorization,
        body: Buffer.concat(parts),
      });
      response.writeHead(reply.status, {
        "Content-Type": reply.binary ? "application/octet-stream" : "application/json",
        "Cache-Control": "no-store",
      });
      response.end(reply.body);
    } catch (error) {
      console.error(error);
      response.destroy();
    }
  });
  let channel: Duplex | null = null; // one live view, as on the board
  server.on("upgrade", (request, socket) => {
    const own = request.headers.origin === `http://${request.headers.host}`;
    if (request.url !== "/api/live" || !own) {
      socket.destroy();
      return;
    }
    // As on the board, a view that is refused leaves the present one alone.
    live(board, request, socket, () => {
      channel?.destroy();
      channel = socket;
    });
  });
  // Closing the server closes the live channel too.
  const close = server.closeAllConnections.bind(server);
  server.closeAllConnections = () => {
    channel?.destroy();
    close();
  };
  await new Promise<void>((ready) => server.listen(port, "127.0.0.1", ready));
  return server;
}

const kFrameMs = 100;

// A text message of a WebSocket, from the server.
function frameOf(text: string): Buffer {
  const body = Buffer.from(text);
  const head =
    body.length < 126
      ? Buffer.from([0x81, body.length])
      : Buffer.from([0x81, 126, body.length >> 8, body.length & 0xff]);
  return Buffer.concat([head, body]);
}

// The first text message of a client, or null if it is not whole or not one. Messages of
// the page are short.
function messageOf(data: Buffer): string | null {
  if (data.length < 6 || data[0] !== 0x81) return null;
  let length = data[1]! & 0x7f;
  let start = 2;
  if (length === 126) {
    length = data.readUInt16BE(2);
    start = 4;
  }
  const mask = data.subarray(start, start + 4);
  const body = data.subarray(start + 4, start + 4 + length);
  if (length > 1024 || body.length !== length) return null;
  return Buffer.from(body.map((byte, i) => byte ^ mask[i % 4]!)).toString("utf8");
}

function live(
  board: Board,
  request: IncomingMessage,
  socket: Duplex,
  opened: () => void,
): void {
  const key = request.headers["sec-websocket-key"];
  const accept = createHash("sha1")
    .update(`${key}258EAFA5-E914-47DA-95CA-C5AB0DC85B11`)
    .digest("base64");
  socket.write(
    "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n" +
      `Connection: Upgrade\r\nSec-WebSocket-Accept: ${accept}\r\n\r\n`,
  );
  let timer: NodeJS.Timeout | null = null;
  let asking = false;
  const end = () => {
    if (timer !== null) clearInterval(timer);
    timer = null;
    socket.destroy();
  };
  socket.on("error", end);
  socket.on("close", end);
  socket.once("data", async (data: Buffer) => {
    try {
      const message = messageOf(data);
      if (message === null || !(await board.openLive(JSON.parse(message)))) return end();
      opened();
      socket.on("data", (next: Buffer) => {
        if ((next[0]! & 0x0f) === 8) end(); // the page closes
      });
      if (socket.destroyed) return;
      timer = setInterval(async () => {
        if (asking) return;
        asking = true;
        try {
          const frame = await board.liveFrame();
          if (frame === undefined) end();
          else if (frame !== null && !socket.destroyed) socket.write(frameOf(frame));
        } catch {
          end();
        } finally {
          asking = false;
        }
      }, kFrameMs);
    } catch {
      end();
    }
  });
}

if (import.meta.main) {
  if (!compilerFound) {
    console.error("g++ not found: the board of the preview cannot be built");
    process.exit(1);
  }
  const server = await startPreview(startBoard(), Number(process.argv[2] ?? 8080));
  const address = server.address() as { port: number };
  console.log(`Page on http://127.0.0.1:${address.port}/ (Ctrl+C to stop)`);
}
