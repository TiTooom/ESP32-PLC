// The fields of the editor. Each tells its content once left.
import type { TextKey } from "../ui/text.ts";
import { h } from "./dom.ts";

export type Words = (key: TextKey, values?: Record<string, string | number>) => string;

export function field(
  name: string,
  value: string,
  label: string,
  told: (typed: string) => void,
  more: Record<string, string | boolean> = {},
): HTMLInputElement {
  return h("input", {
    type: "text",
    "data-field": name,
    "aria-label": label,
    autocomplete: "off",
    spellcheck: "false",
    ...more,
    value,
    onchange: (event: Event) => {
      const input = event.target as HTMLInputElement;
      told(input.value);
      // Refused or put in form, what was typed gives way to what is kept.
      input.value = input.getAttribute("data-value") ?? "";
    },
  });
}

export function select(
  name: string,
  value: string,
  label: string,
  options: [value: string, shown: string, closed?: boolean][],
  chosen: (value: string) => void,
  disabled = false,
): HTMLSelectElement {
  return h(
    "select",
    {
      "data-field": name,
      "aria-label": label,
      disabled,
      value,
      onchange: (event: Event) => chosen((event.target as HTMLSelectElement).value),
    },
    ...options.map(([option, shown, closed]) =>
      h("option", { value: option, selected: option === value, disabled: closed === true }, shown),
    ),
  );
}

export function check(
  name: string,
  checked: boolean,
  label: string,
  told: (checked: boolean) => void,
  disabled = false,
): HTMLInputElement {
  return h("input", {
    type: "checkbox",
    "data-field": name,
    "aria-label": label,
    checked,
    disabled,
    onchange: (event: Event) => told((event.target as HTMLInputElement).checked),
  });
}
