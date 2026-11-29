// The web API of the board (docs/api.md), as the page uses it. Nothing here throws: each
// call gives a value, or the code of what went wrong. Answers are checked before use.
import { isCatalog } from "../compiler/catalog.ts";
import type { BlockType } from "../compiler/catalog.ts";

export type Fetcher = (path: string, init?: RequestInit) => Promise<Response>;

// Where the token of the session is kept.
export interface TokenStore {
  get(): string | null;
  set(token: string | null): void;
}

// error: a code of the board, "unreachable" without an answer, "badAnswer" for one that
// cannot be read. waitS: seconds to wait, with the error "wait". detail: why the board
// refuses a program or settings.
export type Result<T> =
  | { ok: true; value: T }
  | { ok: false; error: string; waitS?: number; detail?: string };

export interface Session {
  api: number;
  password: "none" | "set" | "damaged";
  loggedIn: boolean;
}

export interface BoardInfo {
  id: string; // of the profile
  unit: string; // of this very board
  name: string;
  verified: boolean;
  inputs: string[];
  outputs: string[];
  ethernet: boolean;
  wifi: boolean;
}

// The network settings by their key (docs/api.md, "Network settings").
export type Settings = Record<string, string | number | boolean>;

export interface Status {
  state: "STARTING" | "STOP" | "RUN" | "FAULT";
  fault: { code: string };
  program: { present: boolean; crc: number }; // crc: the check of its binary
  scan: { lastUs: number; maxUs: number };
  inputs: string; // "0" and "1", in the order of the board
  outputs: string;
  network: {
    plant: "none" | "ethernet" | "wifi";
    hotspot: boolean;
    configured: boolean;
    factoryHotspotPassword: boolean;
  };
}

export const kPasswordBytes = { least: 8, most: 64 } as const;

// What the board would refuse in a new password, or null.
export function checkPassword(password: string): "short" | "long" | "characters" | null {
  // Control characters, and halves of a pair, which the board cannot read.
  if (/[\u0000-\u001f\u007f]|\p{Surrogate}/u.test(password)) return "characters";
  const size = new TextEncoder().encode(password).length;
  if (size < kPasswordBytes.least) return "short";
  return size > kPasswordBytes.most ? "long" : null;
}

const kToken = /^[0-9a-f]{32}$/;
// Longer than the board takes to answer: 10 s for each transfer.
const kTimeoutMs = 25000;

type Fields = Record<string, unknown>;
// The value of an answer, or undefined if it does not have the expected form.
type Reader<T> = (answer: Fields) => T | undefined;

const isFields = (value: unknown): value is Fields =>
  typeof value === "object" && value !== null && !Array.isArray(value);
const isText = (value: unknown): value is string => typeof value === "string";
const isFlag = (value: unknown): value is boolean => typeof value === "boolean";
const isCount = (value: unknown): value is number => Number.isInteger(value);
const isBits = (value: unknown): value is string => isText(value) && /^[01]*$/.test(value);
const isTexts = (value: unknown): value is string[] =>
  Array.isArray(value) && value.every(isText);
const oneOf = <T extends string>(value: unknown, values: readonly T[]): value is T =>
  values.includes(value as T);

const readSession: Reader<Session> = ({ api, password, loggedIn }) =>
  isCount(api) && oneOf(password, ["none", "set", "damaged"] as const) && isFlag(loggedIn)
    ? { api, password, loggedIn }
    : undefined;

const readBoard: Reader<BoardInfo> = (answer) => {
  const { id, unit, name, verified, inputs, outputs, ethernet, wifi } = answer;
  return isText(id) &&
    isText(unit) &&
    isText(name) &&
    isFlag(verified) &&
    isTexts(inputs) &&
    isTexts(outputs) &&
    isFlag(ethernet) &&
    isFlag(wifi)
    ? { id, unit, name, verified, inputs, outputs, ethernet, wifi }
    : undefined;
};

const readSettings: Reader<Settings> = (answer) =>
  isText(answer.web) &&
  Object.values(answer).every((value) => isText(value) || isFlag(value) || isCount(value))
    ? (answer as Settings)
    : undefined;

const readStation: Reader<boolean> = ({ autoStart }) =>
  isFlag(autoStart) ? autoStart : undefined;

// The standard blocks; components of the board are not used yet.
const readCatalog: Reader<BlockType[]> = ({ blocks }) =>
  isCatalog(blocks) ? blocks : undefined;

const readStatus: Reader<Status> = ({ state, fault, program, scan, inputs, outputs, network }) => {
  if (!oneOf(state, ["STARTING", "STOP", "RUN", "FAULT"] as const)) return undefined;
  if (!isFields(fault) || !isFields(program) || !isFields(scan) || !isFields(network)) {
    return undefined;
  }
  const { code } = fault;
  const { present, crc } = program;
  const { lastUs, maxUs } = scan;
  const { plant, hotspot, configured, factoryHotspotPassword } = network;
  if (!isText(code) || !isFlag(present) || !isCount(crc)) return undefined;
  if (!isCount(lastUs) || !isCount(maxUs)) return undefined;
  if (!isBits(inputs) || !isBits(outputs)) return undefined;
  if (!oneOf(plant, ["none", "ethernet", "wifi"] as const)) return undefined;
  if (!isFlag(hotspot) || !isFlag(configured) || !isFlag(factoryHotspotPassword)) return undefined;
  return {
    state,
    fault: { code },
    program: { present, crc },
    scan: { lastUs, maxUs },
    inputs,
    outputs,
    network: { plant, hotspot, configured, factoryHotspotPassword },
  };
};

const readToken: Reader<string> = ({ token }) =>
  isText(token) && kToken.test(token) ? token : undefined;

const readNothing: Reader<null> = () => null;

export class Client {
  private readonly fetcher: Fetcher;
  private readonly tokens: TokenStore;
  private readonly timeoutMs: number;

  constructor(fetcher: Fetcher, tokens: TokenStore, timeoutMs: number = kTimeoutMs) {
    this.fetcher = fetcher;
    this.tokens = tokens;
    this.timeoutMs = timeoutMs;
  }

  async session(): Promise<Result<Session>> {
    const asked = this.tokens.get();
    const result = await this.call("GET", "/api/session", readSession);
    if (result.ok && !result.value.loggedIn) this.forget(asked);
    return result;
  }

  // Creates the first password of a board, and logs in.
  createPassword(password: string): Promise<Result<null>> {
    return this.open("/api/password", password);
  }

  login(password: string): Promise<Result<null>> {
    return this.open("/api/login", password);
  }

  // The token is forgotten even if the board does not answer.
  async logout(): Promise<Result<null>> {
    const result = await this.call("POST", "/api/logout", readNothing);
    this.tokens.set(null);
    return result;
  }

  board(): Promise<Result<BoardInfo>> {
    return this.call("GET", "/api/board", readBoard);
  }

  catalog(): Promise<Result<BlockType[]>> {
    return this.call("GET", "/api/catalog", readCatalog);
  }

  // crc: the check of the program to start. The board refuses to start another one,
  // with the error "program_changed".
  run(crc?: number): Promise<Result<null>> {
    return this.call("POST", "/api/run", readNothing, crc === undefined ? undefined : { crc });
  }

  stop(): Promise<Result<null>> {
    return this.call("POST", "/api/stop", readNothing);
  }

  acknowledge(): Promise<Result<null>> {
    return this.call("POST", "/api/acknowledge", readNothing);
  }

  // The program that the board runs.
  putProgram(binary: Uint8Array): Promise<Result<null>> {
    return this.call("PUT", "/api/program", readNothing, binary);
  }

  // The source of the program, which the board keeps as it is.
  putProject(file: Uint8Array): Promise<Result<null>> {
    return this.call("PUT", "/api/project", readNothing, file);
  }

  getProject(): Promise<Result<Uint8Array>> {
    return this.call("GET", "/api/project", readNothing, undefined, true) as Promise<
      Result<Uint8Array>
    >;
  }

  network(): Promise<Result<Settings>> {
    return this.call("GET", "/api/network", readSettings);
  }

  // changes: the keys to change only.
  putNetwork(changes: Settings): Promise<Result<null>> {
    return this.call("PUT", "/api/network", readNothing, changes);
  }

  station(): Promise<Result<boolean>> {
    return this.call("GET", "/api/station", readStation);
  }

  putStation(autoStart: boolean): Promise<Result<null>> {
    return this.call("PUT", "/api/station", readNothing, { autoStart });
  }

  changePassword(current: string, next: string): Promise<Result<null>> {
    return this.call("PUT", "/api/password", readNothing, { current, next });
  }

  // Does not keep the session alive: it ends after 30 minutes without another request.
  status(): Promise<Result<Status>> {
    return this.call("GET", "/api/status", readStatus);
  }

  // Forgets the token that a request carried, unless a later login replaced it: answers
  // may come late.
  private forget(carried: string | null): void {
    if (this.tokens.get() === carried) this.tokens.set(null);
  }

  // After a change that ended every session.
  forgetSession(): void {
    this.tokens.set(null);
  }

  // The token of the session, for the live values.
  bearer(): string | null {
    const stored = this.tokens.get();
    return stored !== null && kToken.test(stored) ? stored : null;
  }

  private async open(path: string, password: string): Promise<Result<null>> {
    const result = await this.call("POST", path, readToken, { password });
    if (!result.ok) return result;
    this.tokens.set(result.value);
    return { ok: true, value: null };
  }

  // body: an object for JSON, or bytes. bytes: the answer is not JSON.
  private async call<T>(
    method: string,
    path: string,
    read: Reader<T>,
    body?: object,
    bytes = false,
  ): Promise<Result<T>> {
    const headers: Record<string, string> = {};
    const stored = this.tokens.get();
    const token = stored !== null && kToken.test(stored) ? stored : null;
    if (token !== null) headers.Authorization = `Bearer ${token}`;
    const binary = body instanceof Uint8Array;
    if (body !== undefined) {
      headers["Content-Type"] = binary ? "application/octet-stream" : "application/json";
    }

    const giveUp = new AbortController();
    const timer = setTimeout(() => giveUp.abort(), this.timeoutMs);
    let status: number;
    let received: Uint8Array;
    try {
      const response = await this.fetcher(path, {
        method,
        headers,
        body:
          body === undefined
            ? undefined
            : binary
              ? (body as Uint8Array<ArrayBuffer>)
              : JSON.stringify(body),
        cache: "no-store",
        signal: giveUp.signal,
      });
      status = response.status;
      received = new Uint8Array(await response.arrayBuffer());
    } catch {
      return { ok: false, error: "unreachable" };
    } finally {
      clearTimeout(timer);
    }
    const succeeded = status >= 200 && status < 300;
    if (succeeded && bytes) return { ok: true, value: received as T };

    let answer: unknown;
    try {
      answer = JSON.parse(new TextDecoder().decode(received));
    } catch {
      return { ok: false, error: "badAnswer" };
    }
    if (!isFields(answer)) return { ok: false, error: "badAnswer" };

    if (succeeded) {
      const value = read(answer);
      return value === undefined ? { ok: false, error: "badAnswer" } : { ok: true, value };
    }
    const { error, waitS, reason, part } = answer;
    if (!isText(error)) return { ok: false, error: "badAnswer" };
    if (error === "not_logged_in") this.forget(stored);
    return {
      ok: false,
      error,
      ...(isCount(waitS) ? { waitS } : {}),
      ...(isText(reason) ? { detail: isText(part) ? `${part}: ${reason}` : reason } : {}),
    };
  }
}
