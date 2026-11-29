// The "?" buttons and the small window each of them opens. The window lies over the page
// and changes nothing of it: what is typed or selected stays.
import { h } from "../ladder/dom.ts";
import { kHelp } from "./help_text.ts";
import type { Topic } from "./help_text.ts";
import { text } from "./text.ts";
import type { Language } from "./text.ts";

// The language of the page, as the document is told it before each drawing.
const language = (): Language => (document.documentElement.lang === "fr" ? "fr" : "en");

// What a screen reader and a tip say of the button.
export const helpLabel = (topic: Topic, spoken = language()) =>
  `${text(spoken, "help")} : ${kHelp[spoken][topic].title}`;

export function helpButton(topic: Topic): HTMLButtonElement {
  return h(
    "button",
    {
      type: "button",
      class: "help",
      "data-help": topic,
      // A button never takes the place of that of another topic.
      "data-key": `help-${topic}`,
      title: helpLabel(topic),
      "aria-label": helpLabel(topic),
      onclick: () => openHelp(topic),
    },
    "?",
  );
}

export function openHelp(topic: Topic): void {
  const spoken = language();
  const { title, parts } = kHelp[spoken][topic];
  const close = () => window.close();
  const content = parts.map((part) =>
    typeof part === "string"
      ? h("p", {}, part)
      : h(
          "dl",
          {},
          ...part.flatMap(([what, does]) => [h("dt", {}, what), h("dd", {}, does)]),
        ),
  );
  const window = h(
    "dialog",
    {
      class: "help-window",
      "aria-label": title,
      // A click on the dialog itself is one beside its content: on what is behind.
      onclick: (event: Event) => {
        if (event.target === window) close();
      },
    },
    h(
      "div",
      { class: "help-content" },
      h("h2", {}, title),
      ...content,
      h(
        "button",
        { type: "button", "data-action": "close-help", onclick: close },
        text(spoken, "helpClose"),
      ),
    ),
  );
  window.addEventListener("close", () => window.remove());
  document.body.append(window);
  window.showModal();
}
