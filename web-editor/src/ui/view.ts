// Draws the screens. Every text goes in as text, never as markup: some come from the board.
import type { BoardInfo } from "../api/client.ts";
import type { BlockType } from "../compiler/catalog.ts";
import type { EditorView } from "../ladder/view.ts";
import type { Screen } from "./flow.ts";
import { helpButton, helpLabel } from "./help.ts";
import { text } from "./text.ts";
import type { Language, TextKey } from "./text.ts";

export interface Actions {
  create(password: string, repeated: string): void;
  login(password: string): void;
  logOut(): void;
  retry(): void;
  reload(): void;
  switchLanguage(): void;
}

// Gives the ladder editor of a board, drawn in a language.
export type ProgramEditor = (
  board: BoardInfo,
  catalog: BlockType[],
  language: Language,
) => EditorView;

type Words = (key: TextKey, values?: Record<string, string | number>) => string;
// Brings a drawn screen up to date without drawing it again: fields keep their content.
type Update = (screen: Screen, busy: boolean) => void;

function element<Tag extends keyof HTMLElementTagNameMap>(
  tag: Tag,
  content = "",
  attributes: Record<string, string> = {},
): HTMLElementTagNameMap[Tag] {
  const made = document.createElement(tag);
  made.textContent = content;
  for (const [name, value] of Object.entries(attributes)) made.setAttribute(name, value);
  return made;
}

function button(content: string, press: () => void): HTMLButtonElement {
  const made = element("button", content, { type: "button" });
  made.addEventListener("click", press);
  return made;
}

// Rewrites a text only when it changes: a screen reader announces each writing.
function write(target: HTMLElement, content: string): void {
  if (target.textContent !== content) target.textContent = content;
  target.hidden = content === "";
}

function passwordForm(
  say: Words,
  name: "create" | "login",
  actions: Actions,
  section: HTMLElement,
): Update {
  const creating = name === "create";
  const form = element("form");
  const field = (key: TextKey, fieldName: string) => {
    const label = element("label", say(key));
    const input = element("input", "", {
      type: "password",
      name: fieldName,
      autocomplete: creating ? "new-password" : "current-password",
    });
    label.append(input);
    form.append(label);
    return input;
  };
  // Tells a password manager what the password is for: there is one account.
  form.append(
    element("input", "", {
      type: "text",
      name: "username",
      autocomplete: "username",
      value: "admin",
      hidden: "",
    }),
  );
  const password = field("password", "password");
  const repeated = creating ? field("repeated", "repeated") : null;
  const notice = element("p", "", { role: "alert", class: "notice" });
  const send = element("button", say(creating ? "create" : "logIn"), { type: "submit" });
  form.append(notice, send);
  form.addEventListener("submit", (event) => {
    event.preventDefault();
    if (repeated === null) actions.login(password.value);
    else actions.create(password.value, repeated.value);
  });

  const heading = element("div", "", { class: "heading" });
  heading.append(
    element("h2", say(creating ? "createTitle" : "loginTitle")),
    helpButton("access"),
  );
  section.append(heading);
  if (creating) section.append(element("p", say("createHelp")));
  section.append(form);

  return (screen, busy) => {
    if (screen.name !== "create" && screen.name !== "login") return;
    const said = screen.notice;
    write(notice, said === null ? "" : say(said.key, { seconds: said.seconds ?? 0 }));
    send.disabled = busy;
  };
}

function home(
  say: Words,
  actions: Actions,
  section: HTMLElement,
  editorOf: (board: BoardInfo, catalog: BlockType[]) => EditorView,
): Update {
  // The editor, which shows the card about the board on one of its pages.
  section.className = "home";
  const card = element("div", "", { class: "card" });
  const place = element("div");
  const title = element("h2");
  const heading = element("div", "", { class: "heading" });
  heading.append(title, helpButton("board"));
  const list = element("dl");
  const row = (key: TextKey) => {
    const name = element("dt", say(key));
    const value = element("dd");
    list.append(name, value);
    return (content: string) => {
      write(value, content);
      name.hidden = content === "";
    };
  };
  const state = row("state");
  const fault = row("fault");
  const program = row("program");
  const warning = () => element("p", "", { class: "warning" });
  const stale = element("p", "", { role: "status", class: "warning" });
  const factory = warning();
  const unverified = warning();
  const leave = button(say("logOut"), actions.logOut);
  card.append(heading, stale, list, factory, unverified, leave);
  section.append(place);

  return (screen, busy) => {
    if (screen.name !== "home") return;
    const { board, status } = screen;
    write(title, board.name);
    write(stale, screen.stale ? say("stale") : "");
    state(status === null ? "" : say(status.state));
    // The code of the fault as the board words it.
    fault(status?.state === "FAULT" ? status.fault.code : "");
    program(status === null ? "" : say(status.program.present ? "programPresent" : "programNone"));
    write(factory, status?.network.factoryHotspotPassword ? say("factoryPassword") : "");
    write(unverified, board.verified ? "" : say("notVerified"));
    leave.disabled = busy;
    const editor = editorOf(board, screen.catalog);
    if (place.firstChild !== editor.element) place.replaceChildren(editor.element);
    editor.show(card, screen.stale ? null : status);
  };
}

function draw(
  say: Words,
  screen: Screen,
  actions: Actions,
  section: HTMLElement,
  program: (board: BoardInfo, catalog: BlockType[]) => EditorView,
): Update {
  switch (screen.name) {
    case "create":
    case "login":
      return passwordForm(say, screen.name, actions, section);
    case "home":
      return home(say, actions, section, program);
    case "damaged":
      section.append(element("h2", say("damagedTitle")), element("p", say("damagedHelp")));
      return () => {};
    case "unreachable":
    case "refused": {
      const said = element("p", "", { role: "status" });
      const again = button(say("retry"), actions.retry);
      section.append(said, again);
      return (shown, busy) => {
        if (shown.name === "unreachable") write(said, say(shown.cause));
        else write(said, say("refusedPage"));
        again.disabled = busy;
      };
    }
    case "otherVersion":
      section.append(
        element("p", say("otherVersion"), { role: "alert" }),
        button(say("reload"), actions.reload),
      );
      return () => {};
    case "loading":
      section.append(element("p", say("loading"), { role: "status" }));
      return () => {};
  }
}

export function createView(
  root: HTMLElement,
  actions: Actions,
  program: ProgramEditor,
): (screen: Screen, busy: boolean, language: Language) => void {
  const header = element("header");
  const other = button("", actions.switchLanguage);
  other.className = "language";
  const about = helpButton("start");
  const corner = element("div", "", { class: "corner" });
  corner.append(other, about);
  header.append(element("h1", "ESP32 PLC"), corner);
  const main = element("main");
  const footer = element("footer");
  root.append(header, main, footer);

  let drawn: { name: Screen["name"]; language: Language; update: Update } | null = null;

  return (screen, busy, language) => {
    if (drawn === null || drawn.name !== screen.name || drawn.language !== language) {
      const say: Words = (key, values) => text(language, key, values);
      // In another language, what was typed stays.
      const typed =
        drawn?.name === screen.name
          ? [...main.querySelectorAll("input")].map((input) => [input.name, input.value] as const)
          : [];
      const section = element("section");
      const update = draw(say, screen, actions, section, (board, catalog) =>
        program(board, catalog, language),
      );
      main.replaceChildren(section);
      for (const [name, value] of typed) {
        const input = section.querySelector<HTMLInputElement>(`input[name="${name}"]`);
        if (input !== null) input.value = value;
      }
      if (drawn?.name !== screen.name) {
        section.querySelector<HTMLInputElement>("input[type=password]")?.focus();
      }
      other.textContent = say("language");
      about.title = helpLabel("start", language);
      about.setAttribute("aria-label", about.title);
      footer.textContent = say("noSafety");
      drawn = { name: screen.name, language, update };
    }
    drawn.update(screen, busy);
  };
}
