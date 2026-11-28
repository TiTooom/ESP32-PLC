// Builds the page of the board: one HTML file holding its style and its code, and the
// content security policy that allows exactly those two.
import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { build, transform } from "esbuild";

export interface Page {
  html: string;
  policy: string;
}

const file = (name: string) => fileURLToPath(new URL(`../src/ui/${name}`, import.meta.url));
// A browser reads every line end as a line feed, and hashes what it reads.
const read = (name: string) => readFileSync(file(name), "utf8").replace(/\r\n?/g, "\n");

// Puts the style and the code into the empty tags of the template.
export function inline(template: string, style: string, script: string): string {
  // What would end the tag, or change how the browser looks for its end.
  if (/<\/style/i.test(style) || /<\/script|<!--/i.test(script)) {
    throw new Error("the style or the code would end its tag");
  }
  let html = template;
  for (const [tag, content] of [
    ["style", style],
    ["script", script],
  ] as const) {
    const empty = `<${tag}></${tag}>`;
    if (!html.includes(empty)) throw new Error(`no place for the ${tag}`);
    html = html.replace(empty, () => `<${tag}>${content}</${tag}>`);
  }
  return html;
}

function policyOf(style: string, script: string): string {
  const hash = (text: string) => `'sha256-${createHash("sha256").update(text).digest("base64")}'`;
  return [
    "default-src 'none'",
    `script-src ${hash(script)}`,
    `style-src ${hash(style)}`,
    "connect-src 'self'", // the API and the live values
    "img-src data:",
    "base-uri 'none'",
    "form-action 'none'",
    "frame-ancestors 'none'",
  ].join("; ");
}

export async function buildPage(): Promise<Page> {
  const bundle = await build({
    entryPoints: [file("main.ts")],
    bundle: true,
    minify: true,
    format: "iife",
    target: "es2022",
    charset: "utf8",
    legalComments: "none",
    write: false,
  });
  const script = bundle.outputFiles[0]!.text;
  const style = (await transform(read("style.css"), { loader: "css", minify: true })).code;
  return { html: inline(read("index.html"), style, script), policy: policyOf(style, script) };
}
