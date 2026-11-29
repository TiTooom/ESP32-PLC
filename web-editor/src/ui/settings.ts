// The settings of the board being changed: network, automatic start, password. No drawing
// here.
import { checkPassword } from "../api/client.ts";
import type { Client, Settings as Values } from "../api/client.ts";
import { kPasswordNotices } from "./flow.ts";
import type { TextKey } from "./text.ts";

export type Value = Values[string];

export interface Said {
  key: TextKey;
  detail?: string;
  bad: boolean;
}

// What the board never gives back, and takes only when typed.
const kSecrets = ["wifi.password", "hotspot.password"];
// A change of these ends every session (docs/api.md).
const endsSessions = (key: string) => /^(web$|ethernet\.|wifi\.)/.test(key);

const kErrors: Record<string, TextKey> = {
  unreachable: "unreachable",
  badAnswer: "badAnswer",
  running: "running",
  busy: "boardBusy",
  write_failed: "writeFailed",
  forbidden: "forbidden",
  not_logged_in: "sessionEnded",
  wrong_password: "wrongPassword",
  bad_password: "passwordRefused",
  wait: "wait",
};

const failure = (error: string): Said => ({
  key: (Object.hasOwn(kErrors, error) ? kErrors[error] : undefined) ?? "failed",
  bad: true,
});

export class Settings {
  autoStart: boolean | null = null;
  confirming = false; // the automatic start waits to be confirmed
  generation = 0; // changes when what was typed must be forgotten
  busy = false;
  notice: Said | null = null;
  private held: Values | null = null; // as read from the board
  private edits: Values = {};
  private readonly client: Client;
  private readonly redraw: () => void;
  private readonly left: (why: TextKey) => void;

  // left: told when the board has ended the session, and why.
  constructor(client: Client, redraw: () => void, left: (why: TextKey) => void) {
    this.client = client;
    this.redraw = redraw;
    this.left = left;
  }

  get loaded(): boolean {
    return this.held !== null;
  }

  get changed(): boolean {
    return Object.keys(this.edits).length > 0;
  }

  // The first settings of a board end the sessions too.
  get endsSessions(): boolean {
    if (!this.changed) return false;
    return this.held?.configured !== true || Object.keys(this.edits).some(endsSessions);
  }

  // True if saving changes the access point, which may be how the page is reached.
  get rejoins(): boolean {
    return Object.keys(this.edits).some((key) => key.startsWith("hotspot."));
  }

  askStart(): void {
    this.confirming = true;
    this.notice = null;
    this.redraw();
  }

  cancelStart(): void {
    this.confirming = false;
    this.redraw();
  }

  // What a field holds cannot be taken.
  reject(why: TextKey): void {
    this.notice = { key: why, bad: true };
    this.redraw();
  }

  value(key: string): Value | undefined {
    if (Object.hasOwn(this.edits, key)) return this.edits[key];
    return kSecrets.includes(key) ? "" : this.held?.[key];
  }

  set(key: string, value: Value): void {
    if (this.held === null) return;
    const unchanged = kSecrets.includes(key) ? value === "" : this.held[key] === value;
    if (unchanged) delete this.edits[key];
    else this.edits[key] = value;
    this.notice = null;
    this.redraw();
  }

  // True when the saved settings will join Wi-Fi without a password.
  get opens(): boolean {
    return this.edits["wifi.password"] === "";
  }

  openNetwork(open: boolean): void {
    if (this.held === null) return;
    if (open) this.edits["wifi.password"] = "";
    else delete this.edits["wifi.password"];
    this.notice = null;
    this.redraw();
  }

  // Reads the board once, if it has not been read yet.
  ensure(): void {
    if (!this.loaded && !this.busy) void this.load();
  }

  revert(): void {
    this.generation++;
    this.edits = {};
    this.notice = null;
    this.redraw();
  }

  // Reads the settings again; what is being changed stays.
  load(): Promise<void> {
    return this.act(async () => {
      const network = await this.client.network();
      if (!network.ok) return failure(network.error);
      const station = await this.client.station();
      if (!station.ok) return failure(station.error);
      this.held = network.value;
      this.autoStart = station.value;
      return null;
    });
  }

  save(): Promise<void> {
    if (!this.changed) return Promise.resolve();
    const edits = { ...this.edits };
    const ends = this.endsSessions;
    return this.act(async () => {
      const saved = await this.client.putNetwork(edits);
      if (!saved.ok) {
        if (saved.error !== "refused") return failure(saved.error);
        return { key: "settingsRefused", detail: saved.detail, bad: true };
      }
      this.edits = {};
      this.generation++;
      if (!ends) {
        const network = await this.client.network();
        if (network.ok) {
          this.held = network.value;
          return { key: "saved", bad: false };
        }
        // Whatever was foreseen, the board decides what ends a session.
        if (network.error !== "not_logged_in") return { key: "savedUnread", bad: true };
      }
      this.held = null;
      this.client.forgetSession();
      this.left("networkChanged");
      return null;
    });
  }

  setAutoStart(autoStart: boolean): Promise<void> {
    this.confirming = false;
    return this.act(async () => {
      const saved = await this.client.putStation(autoStart);
      if (!saved.ok) return failure(saved.error);
      this.autoStart = autoStart;
      return { key: "saved", bad: false };
    });
  }

  changePassword(current: string, next: string, repeated: string): Promise<void> {
    return this.act(async () => {
      const refused = checkPassword(next);
      if (refused !== null) return { key: kPasswordNotices[refused], bad: true };
      if (next !== repeated) return { key: "passwordMismatch", bad: true };
      const result = await this.client.changePassword(current, next);
      if (!result.ok) {
        return { ...failure(result.error), detail: result.waitS?.toString() };
      }
      this.held = null;
      this.client.forgetSession();
      this.left("passwordChanged");
      return null;
    });
  }

  private async act(action: () => Promise<Said | null>): Promise<void> {
    if (this.busy) return;
    this.busy = true;
    this.notice = null;
    this.redraw();
    try {
      this.notice = await action();
    } catch (error) {
      console.error(error);
      this.notice = failure("failed");
    } finally {
      this.busy = false;
      this.redraw();
    }
  }
}
