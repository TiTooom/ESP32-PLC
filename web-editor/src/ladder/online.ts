// What the editor does with the board: transfer, run, stop, acknowledge, read back. No
// drawing here. Nothing that moves outputs or replaces work is done without a confirmation,
// except a stop.
import type { BoardInfo, Client, Result, Status } from "../api/client.ts";
import { kMaxProjectBytes, packProject, unpackProject } from "../model/project_file.ts";
import type { TextKey } from "../ui/text.ts";
import { acceptProject } from "./draft.ts";
import type { Editor } from "./editor.ts";

const kPollMs = 100; // between two looks at the state, after a request
const kPolls = 30;
const kStopAgain = 5; // looks at a board still running before it is asked again

// The program of the board compared with that of the editor. "none": the board has none.
export type Sync = "same" | "differs" | "none";

export type Pending = "transfer" | "run" | "load"; // waits for a confirmation
export type Command = Pending | "stop" | "acknowledge";

// What the latest action ended with.
export interface Outcome {
  key: TextKey;
  detail?: string;
  bad: boolean;
}

const good = (key: TextKey): Outcome => ({ key, bad: false });
const bad = (key: TextKey, detail?: string): Outcome => ({ key, detail, bad: true });
// The reason the board gives for a program that could outlast its share of a scan.
const kTooSlow = "program too slow for the scan period";

const kErrors: Record<string, TextKey> = {
  unreachable: "unreachable",
  badAnswer: "badAnswer",
  running: "running",
  busy: "boardBusy",
  write_failed: "writeFailed",
  forbidden: "forbidden",
  program_changed: "boardChanged",
  not_logged_in: "sessionEnded",
};

// The outcome of a request that failed. The code comes from the network.
const failure = (error: string): Outcome =>
  bad((Object.hasOwn(kErrors, error) ? kErrors[error] : undefined) ?? "failed");

const pause = (ms: number) => new Promise<void>((done) => setTimeout(done, ms));

export class Online {
  status: Status | null = null; // the latest read, or null when in doubt
  pending: Pending | null = null;
  busy = false;
  notice: Outcome | null = null;
  readonly board: BoardInfo;
  private readonly client: Client;
  private readonly editor: Editor;
  private readonly changed: () => void;
  private readonly wait: (ms: number) => Promise<void>;
  private readonly acted: () => void;
  private turn = 0; // of the latest action: an older one says and writes nothing more
  private seen: Status | null | undefined; // the latest given to see()
  private asked: Status | null = null; // the status that a question was about

  // acted: told when an action starts and ends, so that older answers are dropped.
  constructor(
    client: Client,
    editor: Editor,
    board: BoardInfo,
    changed: () => void,
    wait: (ms: number) => Promise<void> = pause,
    acted: () => void = () => {},
  ) {
    this.client = client;
    this.editor = editor;
    this.board = board;
    this.changed = changed;
    this.wait = wait;
    this.acted = acted;
  }

  get sync(): Sync | null {
    if (this.status === null) return null;
    const { present, crc } = this.status.program;
    if (!present) return "none";
    const binary = this.editor.binary();
    // The check of a binary, which the board gives, tells it apart from any other.
    return binary !== null && checkOf(binary) === crc ? "same" : "differs";
  }

  // What the page offers. The board still decides.
  can(command: Command): boolean {
    const state = this.status?.state;
    // A stop is offered whenever something may be running, whatever the page is doing.
    if (command === "stop") return this.busy || (state !== "STOP" && state !== "STARTING");
    if (this.busy) return false;
    switch (command) {
      case "run":
        return state === "STOP" && this.status!.program.present;
      case "acknowledge":
        return state === "FAULT";
      default:
        return true;
    }
  }

  // From the regular look at the board. A status already given is not taken again: it
  // may be older than what an action has read since.
  see(status: Status | null): void {
    if (status === this.seen) return;
    this.seen = status;
    if (!this.busy) this.status = status;
  }

  async refresh(): Promise<void> {
    await this.read(() => true);
    this.changed();
  }

  ask(action: Pending): void {
    if (this.busy) return;
    this.pending = action;
    this.asked = this.status;
    this.notice = null;
    this.changed();
  }

  cancel(): void {
    this.pending = null;
    this.changed();
  }

  async confirm(): Promise<void> {
    const action = this.pending;
    if (action === null) return;
    const asked = this.asked;
    await this.act((current) =>
      action === "transfer"
        ? this.transfer(current, asked)
        : action === "run"
          ? this.run(current, asked)
          : this.load(current),
    );
  }

  // Leaves at once, even during another action, which then writes nothing more.
  stop(): Promise<void> {
    return this.act(async (current) => {
      const asked = await this.client.stop();
      if (!asked.ok) return failure(asked.error);
      for (let i = 0; i < kPolls; i++) {
        await this.wait(kPollMs);
        if (!current()) return null;
        const result = await this.read(current);
        if (!result.ok) continue;
        if (result.value.state !== "RUN") return null;
        // Asked again: a start sent before may have been taken after.
        if (i % kStopAgain === kStopAgain - 1) await this.client.stop();
      }
      return bad("notStopped");
    }, true);
  }

  acknowledge(): Promise<void> {
    return this.act(async (current) => {
      const asked = await this.client.acknowledge();
      if (!asked.ok) return failure(asked.error);
      const gone = await this.until(current, (state) => state !== "FAULT");
      return gone ? null : bad("stillFault");
    });
  }

  // urgent: takes over from an action under way. current: false once taken over.
  private async act(
    action: (current: () => boolean) => Promise<Outcome | null>,
    urgent = false,
  ): Promise<void> {
    if (this.busy && !urgent) return;
    const turn = ++this.turn;
    const current = () => turn === this.turn;
    this.busy = true;
    this.pending = null;
    this.notice = null;
    this.acted();
    this.changed();
    let notice: Outcome | null;
    try {
      notice = await action(current);
    } catch (error) {
      console.error(error);
      notice = bad("failed");
    }
    if (!current()) return;
    this.notice = notice;
    this.busy = false;
    this.acted();
    this.changed();
  }

  private async read(current: () => boolean): Promise<Result<Status>> {
    const result = await this.client.status();
    if (current()) this.status = result.ok ? result.value : null;
    return result;
  }

  // The board tells what a write has changed from its next scan on.
  private async later(current: () => boolean): Promise<Result<Status>> {
    await this.wait(kPollMs);
    return this.read(current);
  }

  // The state is read until it suits, for a few seconds.
  private async until(
    current: () => boolean,
    suits: (state: Status["state"]) => boolean,
  ): Promise<boolean> {
    for (let i = 0; i < kPolls && current(); i++) {
      await this.wait(kPollMs);
      const result = await this.read(current);
      if (result.ok && suits(result.value.state)) return true;
    }
    return false;
  }

  private async transfer(
    current: () => boolean,
    asked: Status | null,
  ): Promise<Outcome | null> {
    // Taken now: the project may be changed while the board answers.
    const { project } = this.editor;
    const binary = this.editor.binary();
    if (binary === null) return bad("fixErrors");
    const packed = await packProject(project);
    if (packed.length > kMaxProjectBytes) return bad("projectTooLarge");

    const status = await this.read(current);
    if (!status.ok) return failure(status.error);
    const { state } = status.value;
    // The question spoke of a stopped board: stopping one was not agreed to.
    if (asked?.state === "STOP" && state !== "STOP") return bad("boardChanged");
    if (state === "FAULT") return bad("acknowledgeFirst");
    if (state !== "STOP") {
      if (!current()) return null;
      const stopped = await this.client.stop();
      if (!stopped.ok) return failure(stopped.error);
      if (!(await this.until(current, (now) => now === "STOP"))) return bad("notStopped");
    }
    if (!current()) return null;

    // The program first: if the board refuses it, nothing of it has changed.
    const loaded = await this.client.putProgram(binary);
    if (!loaded.ok) {
      const now = await this.later(current);
      // An answer may be lost after the board has done what was asked.
      const arrived =
        loaded.error === "unreachable" &&
        now.ok &&
        now.value.program.present &&
        now.value.program.crc === checkOf(binary);
      if (!arrived) {
        if (loaded.error !== "refused") return failure(loaded.error);
        const slow = loaded.detail === kTooSlow;
        return bad(slow ? "programSlow" : "programRefused", loaded.detail);
      }
    }
    if (!current()) return null;
    const saved = await this.client.putProject(packed);
    await this.later(current);
    return saved.ok ? good("transferred") : bad("projectNotSaved");
  }

  private async run(current: () => boolean, asked: Status | null): Promise<Outcome | null> {
    const status = await this.read(current);
    if (!status.ok) return failure(status.error);
    // The program that was agreed to, on a board in the same state.
    const same =
      asked !== null &&
      status.value.state === asked.state &&
      status.value.program.crc === asked.program.crc;
    if (!same) return bad("boardChanged");
    if (!current()) return null;
    const started = await this.client.run(asked.program.crc);
    if (!started.ok) return failure(started.error);
    if (!(await this.until(current, (state) => state !== "STOP"))) return bad("notStarted");
    return this.status?.state === "FAULT" ? bad("FAULT", this.status.fault.code) : null;
  }

  private async load(current: () => boolean): Promise<Outcome | null> {
    const file = await this.client.getProject();
    if (!file.ok) return file.error === "not_found" ? bad("noProject") : failure(file.error);
    const found = acceptProject(await unpackProject(file.value), this.board.id);
    if (!current()) return null;
    if (found.project === null) {
      return bad(found.otherBoard ? "otherBoard" : "projectUnreadable");
    }
    this.editor.load(found.project);
    await this.read(current);
    // A transfer cut in two leaves a project that is not that of the program.
    return this.sync === "differs" ? bad("projectNotOfProgram") : good("loaded");
  }
}

// The check written in the header of a program binary.
function checkOf(binary: Uint8Array): number {
  return new DataView(binary.buffer, binary.byteOffset).getUint32(12, true);
}
