// Starts the page: joins the client, the screens and their drawing to the browser.
import { Client } from "../api/client.ts";
import type { BoardInfo } from "../api/client.ts";
import type { BlockType } from "../compiler/catalog.ts";
import { openDraft } from "../ladder/draft.ts";
import { Editor } from "../ladder/editor.ts";
import { createEditorView } from "../ladder/view.ts";
import type { EditorView } from "../ladder/view.ts";
import { Flow } from "./flow.ts";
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

// The editor of the board last seen. It stays through a new login, with its way back.
let shown: { key: string; view: EditorView; language: Language | null } | null = null;

function openEditor(board: BoardInfo, catalog: BlockType[]): EditorView {
  const draft = openDraft(() => localStorage, board.id);
  const points = { inputs: board.inputs.length, outputs: board.outputs.length };
  const editor = new Editor(draft.project, { board: points, blocks: catalog }, draft.save);
  return createEditorView(editor, () => {
    const warning = draft.warning();
    if (warning === null) return null;
    return warning === "unreadable" ? "draftUnreadable" : "draftNotKept";
  });
}

function programEditor(board: BoardInfo, catalog: BlockType[], wanted: Language): HTMLElement {
  const key = JSON.stringify([board, catalog]);
  if (shown?.key !== key) {
    shown?.view.close();
    shown = { key, view: openEditor(board, catalog), language: null };
  }
  if (shown.language !== wanted) {
    shown.view.draw(wanted);
    shown.language = wanted;
  }
  return shown.view.element;
}

const flow = new Flow(new Client((path, init) => fetch(path, init), token), render);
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
