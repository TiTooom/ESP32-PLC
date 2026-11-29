// Starts the page: joins the client, the screens and their drawing to the browser.
import { Client } from "../api/client.ts";
import type { BoardInfo } from "../api/client.ts";
import { Live } from "../api/live.ts";
import type { LiveSocket } from "../api/live.ts";
import type { BlockType } from "../compiler/catalog.ts";
import { openDraft } from "../ladder/draft.ts";
import { Editor } from "../ladder/editor.ts";
import { Online } from "../ladder/online.ts";
import { createEditorView } from "../ladder/view.ts";
import type { EditorView } from "../ladder/view.ts";
import { Flow } from "./flow.ts";
import { Settings } from "./settings.ts";
import { createSettingsView } from "./settings_view.ts";
import type { SettingsView } from "./settings_view.ts";
import { pickLanguage } from "./text.ts";
import type { Language } from "./text.ts";
import { createView } from "./view.ts";

const kTurnMs = 2000; // between two looks at the board
const kTokenKey = "plc.token";
const kLanguageKey = "plc.language";

// A value kept by the browser, or in memory when it refuses to keep it.
function kept(storage: () => Storage, key: string) {
  let held: string | null = null;
  try {
    held = storage().getItem(key);
  } catch {
    // Storage turned off.
  }
  return {
    get: () => held,
    set(value: string | null): void {
      held = value;
      try {
        if (value === null) storage().removeItem(key);
        else storage().setItem(key, value);
      } catch {
        // Kept for as long as the page is open.
      }
    },
  };
}

// The token lasts as long as the tab, the language choice longer.
const token = kept(() => sessionStorage, kTokenKey);
const chosen = kept(() => localStorage, kLanguageKey);
let language = pickLanguage(chosen.get(), navigator.languages);

const client = new Client((path, init) => fetch(path, init), token);

// The editor of the board last seen. It stays through a new login, with its way back.
interface Shown {
  key: string;
  view: EditorView;
  settings: SettingsView;
  language: Language | null;
  leave(): void; // forgets what was typed and asked
  left: boolean;
}

let shown: Shown | null = null;

type Opened = Pick<Shown, "view" | "settings" | "leave">;

function openEditor(board: BoardInfo, catalog: BlockType[]): Opened {
  // The settings are read again after each end of the session.
  let settings: Settings;
  const read = () => {
    settings = new Settings(client, () => settingsView.redraw(), (why) => {
      read();
      flow.ended(why);
    });
  };
  const settingsView = createSettingsView(() => settings, board);
  read();
  const draft = openDraft(() => localStorage, board.id, board.unit);
  const points = { inputs: board.inputs.length, outputs: board.outputs.length };
  const editor = new Editor(draft.project, { board: points, blocks: catalog }, draft.save);
  const view = createEditorView(
    editor,
    () => {
      const warning = draft.warning();
      if (warning === null) return null;
      return warning === "unreadable" ? "draftUnreadable" : "draftNotKept";
    },
    (changed) =>
      new Online(client, editor, board, changed, undefined, () => flow.invalidate()),
    (told) => new Live(openSocket, () => client.bearer(), told),
    {
      element: settingsView.element,
      shown() {
        settings.ensure();
      },
    },
  );
  return {
    view,
    settings: settingsView,
    // No password typed, and no question asked, waits for whoever logs in next.
    leave() {
      view.leave();
      read();
      settingsView.clear();
    },
  };
}

const openSocket = () =>
  new WebSocket(`ws://${location.host}/api/live`) as unknown as LiveSocket;

function programEditor(board: BoardInfo, catalog: BlockType[], wanted: Language): EditorView {
  const key = JSON.stringify([board, catalog]);
  if (shown?.key !== key) {
    shown?.view.close();
    shown = { key, ...openEditor(board, catalog), language: null, left: false };
  }
  shown.left = false;
  if (shown.language !== wanted) {
    shown.view.draw(wanted);
    shown.settings.draw(wanted);
    shown.language = wanted;
  }
  return shown.view;
}

const flow = new Flow(client, render);
const show = createView(document.body, {
  create: (password, repeated) => void flow.create(password, repeated),
  login: (password) => void flow.login(password),
  logOut: () => void flow.logout(),
  retry: () => void flow.start(),
  reload: () => location.reload(),
  switchLanguage() {
    language = language === "en" ? "fr" : "en";
    chosen.set(language);
    render();
  },
}, programEditor);

function render(): void {
  if (shown !== null && !shown.left && flow.screen.name !== "home") {
    shown.left = true;
    shown.leave();
  }
  document.documentElement.lang = language;
  show(flow.screen, flow.busy, language);
}

// The next turn waits for the end of this one: the board answers one request at a time.
async function turn(): Promise<void> {
  try {
    if (!document.hidden) await flow.tick();
  } finally {
    setTimeout(turn, kTurnMs);
  }
}

render();
void flow.start().then(() => setTimeout(turn, kTurnMs));
