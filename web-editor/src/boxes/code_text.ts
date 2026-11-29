// What the keys do in the code of a box, how it is indented and coloured. Texts only: no
// screen here.

const kLevel = "    ";

// To replace the text from `from` to `to`, then select from `start` to `end`.
export interface Edit {
  from: number;
  to: number;
  text: string;
  start: number;
  end: number;
}

export type Colour = "" | "comment" | "keyword" | "type" | "number";

// A comment (maybe without its end), a word, a number with its units, or anything else.
const kPiece =
  /(\/\/[^\n]*|\/\*[\s\S]*?(?:\*\/|$))|([A-Za-z_][A-Za-z0-9_]*)|((?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)[eE][-+][0-9]+[fF]?|(?:[0-9]|\.[0-9])[0-9A-Za-z_]*(?:\.[0-9A-Za-z_]*)*)|\s+|\.|[^\sA-Za-z0-9_/.]+|\//g;
const kKeywords =
  /^(if|else|for|while|do|switch|case|default|break|continue|const|true|false)$/;
const kTypes = /^(bool|int|dint|real|float|time)$/;

// The text in coloured pieces, which put end to end give it back.
export function pieces(code: string): [Colour, string][] {
  const found: [Colour, string][] = [];
  for (const [text, comment, word, number] of code.matchAll(kPiece)) {
    const colour: Colour =
      comment !== undefined
        ? "comment"
        : number !== undefined
          ? "number"
          : word === undefined
            ? ""
            : kKeywords.test(word)
              ? "keyword"
              : kTypes.test(word)
                ? "type"
                : "";
    const last = found.at(-1);
    if (colour === "" && last?.[0] === "") last[1] += text;
    else found.push([colour, text]);
  }
  return found;
}

// The code with spaces in place of its comments: what is left has the same places.
const blank = (code: string) =>
  pieces(code)
    .map(([colour, text]) =>
      colour === "comment" ? text.replace(/[^\n]/g, " ") : text,
    )
    .join("");

const lineStart = (code: string, at: number) => code.lastIndexOf("\n", at - 1) + 1;
const indentOf = (line: string) => /^[ \t]*/.exec(line)![0];
const isLabel = (bare: string) => /^\s*(case\b.*|default\s*):/.test(bare);

// The braces still open at the end of a text, by the place of each.
function openBraces(bare: string): number[] {
  const open: number[] = [];
  for (let at = 0; at < bare.length; at++) {
    if (bare[at] === "{") open.push(at);
    else if (bare[at] === "}") open.pop();
  }
  return open;
}

// A new line, indented as the code goes on.
export function enter(code: string, from: number, to: number): Edit {
  const start = lineStart(code, from);
  const bare = blank(code);
  const before = bare.slice(start, from).trimEnd();
  const indent = indentOf(code.slice(start, from));
  const opens = before.endsWith("{");
  const more =
    opens || (isLabel(before) && before.endsWith(":")) ? indent + kLevel : indent;
  // The spaces that followed give way to the indentation.
  const end = to + indentOf(code.slice(to)).length;
  const rest = code.slice(end).split("\n", 1)[0]!;
  const edit = (text: string): Edit => {
    const at = from + 1 + more.length;
    return { from, to: end, text, start: at, end: at };
  };
  if (opens && rest.startsWith("}")) return edit(`\n${more}\n${indent}`);
  // A brace that nothing closes yet gets its end.
  const open = openBraces(bare.slice(0, from) + bare.slice(to)).length;
  if (opens && rest === "" && open > 0) return edit(`\n${more}\n${indent}}`);
  return edit(`\n${more}`);
}

// A closing brace typed at the start of a line goes under the line of its opening one; null
// leaves the key to the field.
export function closing(code: string, from: number, to: number): Edit | null {
  const start = lineStart(code, from);
  if (code.slice(start, from).trim() !== "") return null;
  const open = openBraces(blank(code).slice(0, start)).at(-1);
  if (open === undefined) return null;
  const opener = lineStart(code, open);
  const text = `${indentOf(code.slice(opener, open))}}`;
  const at = start + text.length;
  return { from: start, to, text, start: at, end: at };
}

// Tab (in) and Shift+Tab (out), on the cursor or on the selected lines.
export function shift(code: string, from: number, to: number, out: boolean): Edit {
  const start = lineStart(code, from);
  if (!out && !code.slice(from, to).includes("\n")) {
    const text = " ".repeat(kLevel.length - ((from - start) % kLevel.length));
    const at = from + text.length;
    return { from, to, text, start: at, end: at };
  }
  // A selection that ends at the start of a line leaves that line.
  const last = to > from && code[to - 1] === "\n" ? to - 1 : to;
  const found = code.indexOf("\n", last);
  const end = found < 0 ? code.length : found;
  const lines = code.slice(start, end).split("\n");
  const text = lines
    .map((line) => {
      if (out) return line.replace(/^( {1,4}|\t)/, "");
      return line === "" ? line : kLevel + line;
    })
    .join("\n");
  if (from === to) {
    const at = Math.max(start, from - (end - start - text.length));
    return { from: start, to: end, text, start: at, end: at };
  }
  return { from: start, to: end, text, start, end: start + text.length };
}

interface Block {
  switch: boolean;
  labelled: boolean; // a case was met in it: what follows goes one level further
  back: number; // levels it takes back: it opens on the line of a case
}

// The whole code indented by its braces, its cases and its lines without braces. Only the
// room before each line changes; the lines inside a comment are left as typed.
export function format(code: string): string {
  const bare = blank(code).split("\n");
  const blocks: Block[] = [];
  let hanging = 0; // lines without braces that the next line depends on
  let choosing = false; // a switch whose brace is still to come
  let inComment = false;
  const done = code.split("\n").map((line, i) => {
    const kept = inComment;
    // A comment goes on if the last one opened on this line, or before, has no end.
    const open = line.lastIndexOf("/*");
    if (inComment) inComment = !line.includes("*/");
    if (!inComment && open >= 0 && bare[i]!.slice(open).trim() === "") {
      inComment = !line.slice(open + 2).includes("*/");
    }
    const text = line.trim();
    const found = bare[i]!.trim();
    if (kept && found === "") return line;
    const closers = /^(\}\s*)*/.exec(found)![0].split("}").length - 1;
    let back = 0;
    for (let n = 0; n < closers; n++) back += blocks.pop()?.back ?? 0;
    const label = isLabel(found);
    const top = blocks.at(-1);
    let level = blocks.reduce(
      (sum, block) => sum + 1 + Number(block.labelled) - block.back,
      0,
    );
    if (label && top?.labelled === true) level--;
    level -= back;
    if (!found.startsWith("{")) level += hanging;
    if (label && top?.switch === true) top.labelled = true;
    if (/\bswitch\b/.test(found)) choosing = true;
    // The closers at the start are already counted.
    const rest = found.replace(/^(\}\s*)*/, "");
    for (const character of rest) {
      if (character === "{") {
        const back = label && blocks.at(-1)?.labelled === true ? 1 : 0;
        blocks.push({ switch: choosing, labelled: false, back });
        choosing = false;
      } else if (character === "}") blocks.pop();
    }
    if (found !== "") {
      const waits = /^(\}\s*)?(else\s+)?(if|for|while)\s*\(.*\)$|^(\}\s*)?else$/;
      hanging = waits.test(found) ? hanging + 1 : 0;
    }
    return text === "" ? "" : kLevel.repeat(Math.max(level, 0)) + text;
  });
  return done.join("\n");
}
