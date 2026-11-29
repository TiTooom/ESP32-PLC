// Making elements, and bringing those on screen up to date from new ones.

// A function is a handler (one of kHandlers); anything else, an attribute.
type Properties = Record<
  string,
  string | number | boolean | undefined | null | ((event: any) => void)
>;
export type Child = Node | string | null | false;

const kSvg = "http://www.w3.org/2000/svg";

function fill(element: Element, attributes: Properties, children: Child[]): void {
  for (const [name, value] of Object.entries(attributes)) {
    if (typeof value === "function") {
      (element as any)[name] = value;
    } else if (value !== undefined && value !== null && value !== false) {
      element.setAttribute(name, value === true ? "" : String(value));
    }
  }
  for (const child of children) {
    if (child !== null && child !== false) element.append(child);
  }
}

// A text always goes in as text. The attributes "value" and "checked" give the state of a
// field.
export function h<Tag extends keyof HTMLElementTagNameMap>(
  tag: Tag,
  attributes: Properties = {},
  ...children: Child[]
): HTMLElementTagNameMap[Tag] {
  const element = document.createElement(tag);
  const { value, checked, ...rest } = attributes;
  fill(element, rest, children);
  if (checked !== undefined) (element as HTMLInputElement).checked = checked === true;
  if (value !== undefined && value !== null) {
    // Noted as an attribute too: it tells a change of the program from typing.
    element.setAttribute("data-value", String(value));
    (element as HTMLInputElement).value = String(value);
  }
  return element;
}

export function svg(
  tag: string,
  attributes: Properties = {},
  ...children: Child[]
): SVGElement {
  const element = document.createElementNS(kSvg, tag);
  fill(element, attributes, children);
  return element;
}

const kHandlers = [
  "onclick",
  "ondblclick",
  "onchange",
  "onblur",
  "oninput",
  "onkeydown",
  "onpointerdown",
  "onpointerup",
  "onsubmit",
] as const;

// Makes the element on screen look like the new one, keeping it and its children where
// they can be: the focus, and a click under way, stay. Two elements that differ in tag or
// in "data-key" are not the same, and the new one takes the place.
export function update(shown: Element, next: Element): void {
  if (
    shown.tagName !== next.tagName ||
    shown.getAttribute("data-key") !== next.getAttribute("data-key")
  ) {
    shown.replaceWith(next);
    return;
  }
  const changed = shown.getAttribute("data-value") !== next.getAttribute("data-value");
  for (const { name } of [...shown.attributes]) {
    if (!next.hasAttribute(name)) shown.removeAttribute(name);
  }
  for (const { name, value } of [...next.attributes]) {
    if (shown.getAttribute(name) !== value) shown.setAttribute(name, value);
  }
  for (const handler of kHandlers) (shown as any)[handler] = (next as any)[handler];

  const former = [...shown.childNodes];
  const wanted = [...next.childNodes];
  wanted.forEach((child, i) => {
    const old = former[i];
    if (old === undefined) shown.append(child);
    else if (old instanceof Element && child instanceof Element) update(old, child);
    else if (old instanceof Text && child instanceof Text) {
      if (old.data !== child.data) old.data = child.data;
    } else shown.replaceChild(child, old);
  });
  for (const old of former.slice(wanted.length)) old.remove();

  if (shown instanceof HTMLInputElement && next instanceof HTMLInputElement) {
    if (shown.type === "checkbox" || shown.type === "radio") {
      shown.checked = next.checked;
      return;
    }
  }
  if (next.hasAttribute("data-value")) {
    const field = shown as HTMLInputElement;
    const value = next.getAttribute("data-value")!;
    // What is being typed is left alone, unless the program has changed under it.
    if (changed || document.activeElement !== shown || field.tagName === "SELECT") {
      if (field.value !== value) field.value = value;
    }
  }
}
