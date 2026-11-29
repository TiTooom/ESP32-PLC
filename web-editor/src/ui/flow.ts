// Which screen the page shows, and what moves from one to another. No drawing here.
import { checkPassword } from "../api/client.ts";
import type { BlockType } from "../compiler/catalog.ts";
import type { BoardInfo, Client, Result, Session, Status } from "../api/client.ts";
import type { TextKey } from "./text.ts";

// What a screen says about the latest action. seconds: of a wait.
export interface Notice {
  key: TextKey;
  seconds?: number;
}

export type Screen =
  // refused: the board answers, and will not serve this page.
  | { name: "loading" | "damaged" | "refused" | "otherVersion" }
  // cause: no answer, or one that cannot be read.
  | { name: "unreachable"; cause: "unreachable" | "badAnswer" }
  | { name: "create" | "login"; notice: Notice | null }
  // stale: the latest status could not be read, the one shown is old.
  | ({ name: "home"; status: Status | null; stale: boolean } & Station);

// What the page knows of the board once logged in.
interface Station {
  board: BoardInfo;
  catalog: BlockType[];
}

const kApiVersion = 1;

const kNotices: Record<string, TextKey> = {
  unreachable: "unreachable",
  badAnswer: "badAnswer",
  wrong_password: "wrongPassword",
  bad_password: "passwordRefused",
  password_exists: "passwordExists",
  forbidden: "forbidden",
  running: "running",
  busy: "boardBusy",
  write_failed: "writeFailed",
};

// The code comes from the network: it may name what every object has.
const noticeOf = (error: string): Notice => ({
  key: (Object.hasOwn(kNotices, error) ? kNotices[error] : undefined) ?? "failed",
});

// The screen of a board that cannot be used, for what it answered.
function lost(error: string): Screen {
  if (error === "forbidden") return { name: "refused" };
  return { name: "unreachable", cause: error === "badAnswer" ? "badAnswer" : "unreachable" };
}

export const kPasswordNotices = {
  short: "passwordShort",
  long: "passwordLong",
  characters: "passwordCharacters",
} as const;

export class Flow {
  screen: Screen = { name: "loading" };
  busy = false; // an action of the user is under way
  private readonly client: Client;
  private readonly changed: () => void;
  // Counts the screens and actions: what was asked before the latest one is dropped.
  private turn = 0;
  private ticking = false;

  constructor(client: Client, changed: () => void) {
    this.client = client;
    this.changed = changed;
  }

  start(): Promise<void> {
    return this.act(() => this.enter());
  }

  create(password: string, repeated: string): Promise<void> {
    return this.act(async () => {
      const refused = checkPassword(password);
      if (refused !== null) return this.show(form("create", kPasswordNotices[refused]));
      if (password !== repeated) return this.show(form("create", "passwordMismatch"));
      const result = await this.client.createPassword(password);
      if (result.ok) return this.home();
      if (result.error === "password_exists") return this.show(form("login", "passwordExists"));
      if (result.error === "damaged") return this.show({ name: "damaged" });
      // Only a board never set up takes a first password.
      const notice: Notice =
        result.error === "forbidden" ? { key: "createForbidden" } : noticeOf(result.error);
      this.show({ name: "create", notice });
    });
  }

  login(password: string): Promise<void> {
    return this.act(async () => {
      const result = await this.client.login(password);
      if (result.ok) return this.home();
      if (result.error === "no_password") return this.show({ name: "create", notice: null });
      if (result.error === "damaged") return this.show({ name: "damaged" });
      const notice: Notice =
        result.error === "wait"
          ? { key: "wait", seconds: result.waitS ?? 0 }
          : noticeOf(result.error);
      this.show({ name: "login", notice });
    });
  }

  // What was asked before now is dropped: the board has been worked since.
  invalidate(): void {
    this.turn++;
  }

  // The board has ended the session, after a change asked by the page.
  ended(why: TextKey): void {
    this.turn++;
    this.show(form("login", why));
  }

  logout(): Promise<void> {
    return this.act(async () => {
      const result = await this.client.logout();
      const ended = result.ok || result.error === "not_logged_in";
      this.show(ended ? { name: "login", notice: null } : form("login", "logoutUnconfirmed"));
    });
  }

  // To be called every few seconds: follows the board without disturbing the user.
  async tick(): Promise<void> {
    if (this.busy || this.ticking) return;
    this.ticking = true;
    const turn = this.turn;
    try {
      const screen = this.screen;
      if (screen.name === "home") {
        const result = await this.client.status();
        if (turn === this.turn) this.follow(screen, screen.status, result);
      } else if (screen.name === "unreachable") {
        await this.act(() => this.enter());
      } else if (screen.name !== "loading" && screen.name !== "refused") {
        const result = await this.client.session();
        if (turn === this.turn && result.ok) this.followPassword(result.value);
      }
    } finally {
      this.ticking = false;
    }
  }

  private async act(action: () => Promise<void>): Promise<void> {
    if (this.busy) return;
    this.busy = true;
    this.turn++;
    this.changed();
    try {
      await action();
    } finally {
      this.busy = false;
      this.changed();
    }
  }

  private show(screen: Screen): void {
    this.screen = screen;
    this.changed();
  }

  private async enter(): Promise<void> {
    const result = await this.client.session();
    if (!result.ok) return this.show(lost(result.error));
    const { api, password, loggedIn } = result.value;
    if (api !== kApiVersion) return this.show({ name: "otherVersion" });
    if (loggedIn) return this.home();
    this.show(screenOf(password));
  }

  private async home(): Promise<void> {
    const board = await this.client.board();
    if (!board.ok) return this.leave(board.error);
    const catalog = await this.client.catalog();
    if (!catalog.ok) return this.leave(catalog.error);
    const station = { board: board.value, catalog: catalog.value };
    this.follow(station, null, await this.client.status());
  }

  // When what the home screen needs cannot be read.
  private leave(error: string): void {
    this.show(error === "not_logged_in" ? form("login", "sessionEnded") : lost(error));
  }

  private follow(station: Station, former: Status | null, result: Result<Status>): void {
    const { board, catalog } = station;
    if (result.ok) {
      this.show({ name: "home", board, catalog, status: result.value, stale: false });
    } else if (result.error === "not_logged_in") {
      this.show(form("login", "sessionEnded"));
    } else if (result.error === "forbidden") {
      this.show({ name: "refused" });
    } else {
      this.show({ name: "home", board, catalog, status: former, stale: true });
    }
  }

  // On a screen that waits for the user, while somebody else may change the board.
  private followPassword({ api, password }: Session): void {
    if (api !== kApiVersion) {
      if (this.screen.name !== "otherVersion") this.show({ name: "otherVersion" });
      return;
    }
    const wanted = screenOf(password);
    if (wanted.name === this.screen.name) return;
    // Somebody else created the password while this page was about to.
    const taken = this.screen.name === "create" && wanted.name === "login";
    this.show(taken ? form("login", "passwordExists") : wanted);
  }
}

function form(name: "create" | "login", key: TextKey): Screen {
  return { name, notice: { key } };
}

function screenOf(password: Session["password"]): Screen {
  if (password === "none") return { name: "create", notice: null };
  if (password === "set") return { name: "login", notice: null };
  return { name: "damaged" };
}
