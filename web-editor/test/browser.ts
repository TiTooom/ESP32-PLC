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
  // The room the page has, in points.
  size(width: number, height: number): Promise<void>;
  open(url: string): Promise<void>;
  // The value of an expression of the page.
  read<T>(expression: string): Promise<T>;
  // Until the expression is true.
  until(expression: string): Promise<void>;
  // Presses the mouse in the middle of an element, which must be what shows there.
  click(selector: string): Promise<void>;
  doubleClick(selector: string): Promise<void>;
  // Presses the mouse on an element and releases it on another.
  drag(from: string, to: string): Promise<void>;
  // Types into the element that has the focus.
  type(words: string): Promise<void>;
  // "Tab", "Enter", "Escape", "Delete", or a letter, with the Control key or not.
  key(name: string, control?: boolean, shift?: boolean): Promise<void>;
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
  // The address of the page of the browser, or nothing while it is starting.
  async function address(): Promise<string | undefined> {
    if (!existsSync(portFile)) return;
    let port: string | undefined;
    try {
      port = readFileSync(portFile, "utf8").split("\n")[0];
    } catch {
      return; // Windows refuses while the browser writes it
    }
    if (!port) return;
    const list = (await (await fetch(`http://127.0.0.1:${port}/json/list`)).json()) as {
      type: string;
      webSocketDebuggerUrl: string;
    }[];
    return list.find((entry) => entry.type === "page")?.webSocketDebuggerUrl;
  }

  async function connect(): Promise<WebSocket> {
    let target: string | undefined;
    while (target === undefined) {
      if (Date.now() > deadline) throw new Error("the browser did not start");
      await wait(50);
      target = await address();
    }
    const socket = new WebSocket(target);
    await new Promise((opened, failed) => {
      socket.addEventListener("open", opened);
      socket.addEventListener("error", failed);
    });
    return socket;
  }

  // A browser left running would keep the tests from ending.
  const socket = await connect().catch((error: unknown) => {
    child.kill();
    throw error;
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

  // The middle of an element, which must be what shows there.
  function middle(selector: string): Promise<{ x: number; y: number }> {
    const shown = selector.replace(/["`\\]/g, " ");
    return read(`(() => {
      const element = document.querySelector(${JSON.stringify(selector)});
      if (element === null) throw new Error("no element ${shown}");
      element.scrollIntoView({ block: "center", inline: "center" });
      const box = element.getBoundingClientRect();
      const x = box.x + box.width / 2;
      const y = box.y + box.height / 2;
      if (!element.contains(document.elementFromPoint(x, y))) {
        throw new Error("covered ${shown}");
      }
      return { x, y };
    })()`);
  }

  async function mouse(types: string[], at: { x: number; y: number }, clickCount = 1) {
    for (const type of types) {
      await send("Input.dispatchMouseEvent", { type, ...at, button: "left", clickCount });
    }
  }

  return {
    complaints,
    requests,
    async size(width, height) {
      const metrics = { width, height, deviceScaleFactor: 1, mobile: false };
      await send("Emulation.setDeviceMetricsOverride", metrics);
    },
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
    async click(selector) {
      await mouse(["mousePressed", "mouseReleased"], await middle(selector));
    },
    async doubleClick(selector) {
      const at = await middle(selector);
      await mouse(["mousePressed", "mouseReleased"], at);
      await mouse(["mousePressed", "mouseReleased"], at, 2);
    },
    async drag(from, to) {
      await mouse(["mousePressed"], await middle(from));
      const end = await middle(to);
      await mouse(["mouseMoved", "mouseReleased"], end);
    },
    async type(words) {
      await send("Input.insertText", { text: words });
    },
    async key(name, control = false, shift = false) {
      const codes: Record<string, number> = { Tab: 9, Enter: 13, Escape: 27, Delete: 46 };
      const event = {
        key: name,
        windowsVirtualKeyCode: codes[name] ?? name.toUpperCase().charCodeAt(0),
        modifiers: (control ? 2 : 0) + (shift ? 8 : 0),
      };
      // The character of Enter is what makes a field take its content.
      const text = name === "Enter" ? { text: "\r" } : {};
      await send("Input.dispatchKeyEvent", {
        type: name === "Enter" ? "keyDown" : "rawKeyDown",
        ...event,
        ...text,
      });
      await send("Input.dispatchKeyEvent", { type: "keyUp", ...event });
    },
    async close() {
      const gone = new Promise<void>((done) => {
        if (child.exitCode !== null || child.signalCode !== null) return done();
        const force = globalThis.setTimeout(() => {
          child.kill();
          done();
        }, 5000);
        child.once("exit", () => {
          clearTimeout(force);
          done();
        });
      });
      // The browser may leave without answering: its end is what is waited for.
      socket.send(JSON.stringify({ id: ++sent, method: "Browser.close" }));
      await gone;
      socket.close();
      try {
        rmSync(profile, { recursive: true, force: true, maxRetries: 10, retryDelay: 100 });
      } catch {
        // Windows may still hold a file of the profile: it stays in the temporary folder.
      }
    },
  };
}
