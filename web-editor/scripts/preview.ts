// Tries the page on the PC: serves it as the board would, with the web API of the firmware
// behind. Nothing is kept from one run to the next.
//
//   npm run preview [port]
import { createServer } from "node:http";
import type { Server } from "node:http";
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
  await new Promise<void>((ready) => server.listen(port, "127.0.0.1", ready));
  return server;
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
