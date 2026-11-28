// A page driven in a real browser without a window, through its debugging protocol. Uses
// Chrome, Edge or Chromium (or the program named by the BROWSER variable).
import { spawn } from "node:child_process";
import { existsSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { setTimeout as wait } from "node:timers/promises";

const kBrowsers = [
  "C:/Program Files/Google/Chrome/Application/chrome.exe",
  "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe",
  "/usr/bin/chromium",
  "/usr/bin/chromium-browser",
  "/usr/bin/google-chrome",
  "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
];

export const browserPath = [process.env.BROWSER, ...kBrowsers].find(
  (path) => path !== undefined && existsSync(path),
);

const kWaitMs = 15000;

export interface Tab {
  // What the console of the page and the browser complained about.
  complaints: string[];
  // Every address the page asked for.
  requests: string[];
  open(url: string): Promise<void>;
  // The value of an expression of the page.
  read<T>(expression: string): Promise<T>;
  // Until the expression is true.
  until(expression: string): Promise<void>;
  close(): Promise<void>;
}

export async function startBrowser(language = "en-US"): Promise<Tab> {
  const profile = mkdtempSync(join(tmpdir(), "plc-browser-"));
  const child = spawn(
    browserPath!,
    [
      "--headless=new",
      "--disable-gpu",
      "--no-first-run",
      "--no-default-browser-check",
      "--disable-extensions",
      "--disable-background-networking",
      `--lang=${language}`,
      `--accept-lang=${language}`,
      "--remote-debugging-port=0",
      `--user-data-dir=${profile}`,
      "about:blank",
    ],
    { stdio: "ignore" },
  );

  const portFile = join(profile, "DevToolsActivePort");
  const deadline = Date.now() + kWaitMs;
  let target: string | undefined;
  while (target === undefined) {
    if (Date.now() > deadline) {
      child.kill();
      throw new Error("the browser did not start");
    }
    await wait(50);
    if (!existsSync(portFile)) continue;
    const port = readFileSync(portFile, "utf8").split("\n")[0];
    if (!port) continue;
    const list = (await (await fetch(`http://127.0.0.1:${port}/json/list`)).json()) as {
      type: string;
      webSocketDebuggerUrl: string;
    }[];
    target = list.find((entry) => entry.type === "page")?.webSocketDebuggerUrl;
  }

  const socket = new WebSocket(target);
  await new Promise((opened, failed) => {
    socket.addEventListener("open", opened);
    socket.addEventListener("error", failed);
  });

  const complaints: string[] = [];
  const requests: string[] = [];
  const waiting = new Map<number, (message: any) => void>();
  let sent = 0;
  socket.addEventListener("message", ({ data }) => {
    const message = JSON.parse(String(data));
    if (message.id !== undefined) {
      waiting.get(message.id)?.(message);
      waiting.delete(message.id);
    } else if (message.method === "Runtime.exceptionThrown") {
      complaints.push(message.params.exceptionDetails.exception?.description ?? "exception");
    } else if (message.method === "Runtime.consoleAPICalled") {
      complaints.push(message.params.args.map((arg: any) => arg.value ?? arg.description).join(" "));
    } else if (message.method === "Log.entryAdded") {
      const { source, text, url } = message.params.entry;
      complaints.push(`${source}: ${text} ${url ?? ""}`);
    } else if (message.method === "Network.requestWillBeSent") {
      requests.push(message.params.request.url);
    }
  });

  function send(method: string, params: object = {}): Promise<any> {
    const id = ++sent;
    return new Promise((done, failed) => {
      const timer = globalThis.setTimeout(() => failed(new Error(`${method}: no answer`)), kWaitMs);
      waiting.set(id, (message) => {
        clearTimeout(timer);
        if (message.error) failed(new Error(`${method}: ${message.error.message}`));
        else done(message.result);
      });
      socket.send(JSON.stringify({ id, method, params }));
    });
  }

  for (const domain of ["Runtime", "Log", "Network", "Page"]) await send(`${domain}.enable`);

  async function read<T>(expression: string): Promise<T> {
    const { result, exceptionDetails } = await send("Runtime.evaluate", {
      expression,
      returnByValue: true,
      awaitPromise: true,
    });
    if (exceptionDetails) {
      throw new Error(exceptionDetails.exception?.description ?? "the expression failed");
    }
    return result.value as T;
  }

  return {
    complaints,
    requests,
    async open(url) {
      await send("Page.navigate", { url });
    },
    read,
    async until(expression) {
      const end = Date.now() + kWaitMs;
      let last: unknown;
      while (Date.now() < end) {
        try {
          if (await read(`Boolean(${expression})`)) return;
        } catch (error) {
          last = error; // while a page loads
        }
        await wait(50);
      }
      const shown = await read("document.body?.innerText").catch(() => "");
      throw new Error(`never true: ${expression}\n${shown}\n${last ?? ""}`);
    },
    async close() {
      await send("Browser.close").catch(() => {});
      await new Promise((done) => {
        if (child.exitCode !== null) done(null);
        child.on("exit", done);
        globalThis.setTimeout(() => {
          child.kill();
          done(null);
        }, 5000).unref();
      });
      try {
        rmSync(profile, { recursive: true, force: true, maxRetries: 10, retryDelay: 100 });
      } catch {
        // Windows may still hold a file of the profile: it stays in the temporary folder.
      }
    },
  };
}
