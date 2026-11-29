// The settings of a board on screen. Every text goes in as text.
import type { BoardInfo } from "../api/client.ts";
import { h, update } from "../ladder/dom.ts";
import type { Child } from "../ladder/dom.ts";
import { check, field, select } from "../ladder/fields.ts";
import type { Words } from "../ladder/fields.ts";
import { helpButton } from "./help.ts";
import type { Topic } from "./help_text.ts";
import type { Settings } from "./settings.ts";
import { text } from "./text.ts";
import type { Language, TextKey } from "./text.ts";

export interface SettingsView {
  element: HTMLElement;
  draw(language: Language): void;
  redraw(): void;
  clear(): void; // draws new fields: nothing typed stays
}

const kAddresses: [string, TextKey][] = [
  ["address", "ipAddress"],
  ["mask", "ipMask"],
  ["gateway", "ipGateway"],
  ["dns", "ipDns"],
];

export function createSettingsView(settings: () => Settings, board: BoardInfo): SettingsView {
  const element = h("div", { class: "settings" }, h("div"));
  let language: Language = "en";

  let generation = 0; // of the settings drawn; they may not exist yet

  const redraw = () => {
    const say: Words = (key, values) => text(language, key, values);
    update(element.firstElementChild!, whole(say));
    if (settings().generation === generation) return;
    // What was typed for the networks has been saved or given up.
    generation = settings().generation;
    for (const field of element.querySelectorAll<HTMLInputElement>("input[data-secret]")) {
      field.value = "";
    }
  };

  const heading = (title: string, topic: Topic) =>
    h("div", { class: "heading" }, h("h3", {}, title), helpButton(topic));

  const labelled = (label: string, control: HTMLElement, line = false) =>
    h("label", line ? { class: "line" } : {}, ...(line ? [control, label] : [label, control]));

  const typed = (say: Words, key: string, label: TextKey, more: Record<string, string> = {}) =>
    labelled(
      say(label),
      field(
        key,
        String(settings().value(key) ?? ""),
        say(label),
        (value) => settings().set(key, value),
        more,
      ),
    );

  const flag = (say: Words, key: string, label: TextKey) =>
    labelled(
      say(label),
      check(key, settings().value(key) === true, say(label), (on) => settings().set(key, on)),
      true,
    );

  const number = (say: Words, key: string, label: TextKey) =>
    labelled(
      say(label),
      field(
        key,
        String(settings().value(key) ?? ""),
        say(label),
        (value) => {
          // Only whole numbers travel; the board judges their range.
          if (/^\d{1,9}$/.test(value.trim())) settings().set(key, Number(value));
          else settings().reject("badNumber");
        },
        { inputmode: "numeric" },
      ),
    );

  // Tells a password manager whose password this is: not the administrator's, for the
  // networks.
  const account = (name: string) =>
    h("input", {
      type: "text",
      name: "username",
      autocomplete: "username",
      value: name,
      hidden: true,
    });

  // Each network with a password has its own form, as password managers expect. Only the
  // buttons act: the Enter key sends nothing.
  const keyed = (name: string, ...content: Child[]) =>
    h("form", { onsubmit: (event: Event) => event.preventDefault() }, account(name), ...content);

  // A password, which the board never gives back. What is typed never goes into the
  // markup: the field alone holds it, until it is emptied.
  const secret = (say: Words, key: string, kept: boolean) =>
    labelled(
      say("password"),
      h("input", {
        type: "password",
        "data-field": key,
        "data-secret": true,
        autocomplete: "new-password",
        placeholder: kept ? say("unchanged") : "",
        onchange: (event: Event) =>
          settings().set(key, (event.target as HTMLInputElement).value),
      }),
    );

  function link(say: Words, part: "ethernet" | "wifi", title: TextKey): HTMLElement {
    const fixed = settings().value(`${part}.dhcp`) === false;
    const confirmed = settings().value(`${part}.confirmed`) === true;
    return h(
      "fieldset",
      {},
      h("legend", {}, say(title)),
      flag(say, `${part}.enabled`, "enabled"),
      part === "wifi" ? typed(say, "wifi.ssid", "ssid") : null,
      part === "wifi"
        ? secret(say, "wifi.password", settings().value("wifi.passwordSet") === true)
        : null,
      part === "wifi"
        ? labelled(
            say("openNetwork"),
            check("wifi.open", settings().opens, say("openNetwork"), (on) =>
              settings().openNetwork(on),
            ),
            true,
          )
        : null,
      flag(say, `${part}.dhcp`, "dhcp"),
      ...(fixed
        ? kAddresses.map(([key, label]) => typed(say, `${part}.${key}`, label))
        : []),
      h("p", { class: "hint" }, say(confirmed ? "linkConfirmed" : "linkUnconfirmed")),
    );
  }

  function network(say: Words): HTMLElement {
    const now = settings();
    const button = (
      action: string,
      label: TextKey,
      press: () => void,
      enabled: boolean,
    ) =>
      h(
        "button",
        { type: "button", "data-action": action, disabled: !enabled, onclick: press },
        say(label),
      );
    const shown: Child[] = now.loaded
      ? [
          labelled(
            say("webAccess"),
            select(
              "web",
              String(now.value("web")),
              say("webAccess"),
              [
                ["plant", say("webPlant")],
                ["hotspot", say("webHotspot")],
              ],
              (value) => now.set("web", value),
            ),
          ),
          number(say, "fallbackS", "fallbackS"),
          number(say, "retryS", "retryS"),
          board.ethernet ? link(say, "ethernet", "ethernetTitle") : null,
          board.wifi ? keyed("wifi", link(say, "wifi", "wifiTitle")) : null,
          board.wifi
            ? keyed(
                "hotspot",
                h(
                  "fieldset",
                  {},
                  h("legend", {}, say("hotspotTitle")),
                  typed(say, "hotspot.ssid", "ssid"),
                  secret(say, "hotspot.password", true),
                ),
              )
            : null,
          h("p", { class: "warning" }, now.endsSessions ? say("saveEnds") : ""),
          h("p", { class: "warning" }, now.rejoins ? say("joinAgain") : ""),
        ]
      : [h("p", {}, say("loading"))];
    return h(
      "section",
      {},
      heading(say("networkTitle"), "network"),
      ...shown,
      h(
        "div",
        { class: "buttons" },
        button("save", "save", () => void now.save(), now.changed && !now.busy),
        button("revert", "revert", () => now.revert(), now.changed && !now.busy),
        button("reload", "loadSettings", () => void now.load(), !now.busy),
      ),
    );
  }

  function start(say: Words): HTMLElement {
    const now = settings();
    return h(
      "section",
      {},
      heading(say("startTitle"), "autostart"),
      labelled(
        say("autoStart"),
        check(
          "autoStart",
          now.autoStart === true,
          say("autoStart"),
          (on) => {
            // Outputs will move at a start that nobody watches: asked for first.
            if (on) now.askStart();
            else void now.setAutoStart(false);
          },
          now.autoStart === null || now.busy,
        ),
        true,
      ),
      now.confirming
        ? h(
            "div",
            { class: "buttons", role: "alertdialog" },
            h("span", { class: "warning" }, say("confirmStart")),
            h(
              "button",
              {
                type: "button",
                "data-action": "confirm-start",
                onclick: () => void now.setAutoStart(true),
              },
              say("enable"),
            ),
            h(
              "button",
              { type: "button", onclick: () => now.cancelStart() },
              say("cancel"),
            ),
          )
        : null,
    );
  }

  function password(say: Words): HTMLElement {
    // These fields hold nothing of the program: what is typed stays where it is.
    const input = (name: string, label: TextKey, autocomplete: string) =>
      labelled(
        say(label),
        h("input", { type: "password", "data-field": name, name, autocomplete }),
      );
    return h(
      "section",
      {},
      heading(say("passwordTitle"), "password"),
      h(
        "form",
        {
          onsubmit: (event: Event) => {
            event.preventDefault();
            const form = event.target as HTMLFormElement;
            const of = (name: string) =>
              (form.elements.namedItem(name) as HTMLInputElement).value;
            void settings().changePassword(of("current"), of("next"), of("repeated"));
          },
        },
        account("admin"),
        input("current", "currentPassword", "current-password"),
        input("next", "newPassword", "new-password"),
        input("repeated", "repeated", "new-password"),
        h(
          "button",
          { type: "submit", "data-action": "password", disabled: settings().busy },
          say("changePassword"),
        ),
      ),
    );
  }

  function whole(say: Words): HTMLElement {
    const { notice, busy } = settings();
    const said =
      notice === null
        ? ""
        : say(notice.key, { seconds: notice.detail ?? 0 }) +
          (notice.detail === undefined || notice.key === "wait" ? "" : ` (${notice.detail})`);
    return h(
      "div",
      {},
      network(say),
      start(say),
      password(say),
      h(
        "p",
        { class: notice?.bad ? "said warning" : "said", role: "status" },
        busy ? say("working") : said,
      ),
    );
  }

  return {
    element,
    draw(wanted) {
      language = wanted;
      redraw();
    },
    redraw,
    clear() {
      element.replaceChildren(h("div"));
      redraw();
    },
  };
}
