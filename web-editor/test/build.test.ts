// The page as it is embedded in the firmware: one file, and the policy that goes with it.
import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { before, describe, test } from "node:test";
import { gzipSync } from "node:zlib";
import { buildPage, inline } from "../scripts/page.ts";
import type { Page } from "../scripts/page.ts";

const kBudgetBytes = 500 * 1024; // compressed

describe("page", () => {
  let page: Page;
  before(async () => {
    page = await buildPage();
  });

  const parts = (tag: "script" | "style") => [
    ...page.html.matchAll(new RegExp(`<${tag}>([\\s\\S]*?)</${tag}>`, "g")),
  ];

  test("is one file that asks for nothing else", () => {
    assert.match(page.html, /^<!doctype html>/i);
    assert.equal(parts("script").length, 1);
    assert.equal(parts("style").length, 1);
    assert.equal(page.html.match(/<script|<style/g)?.length, 2);
    assert.doesNotMatch(page.html, /\s(src|href)=(?!"data:)/);
    assert.doesNotMatch(page.html, /@import|url\(/);
    assert.match(page.html, /<link rel="?icon"? href="data:,?"/);
    assert.match(page.html, /name="?viewport"?/);
    assert.match(page.html, /charset="?utf-8"?/i);
  });

  // A browser reads line ends as one character before it hashes.
  test("holds no carriage return", () => {
    assert.equal(page.html.includes("\r"), false);
  });

  test("its policy allows its own code and style, and nothing from elsewhere", () => {
    const hash = (text: string) => `'sha256-${createHash("sha256").update(text).digest("base64")}'`;
    assert.deepEqual(page.policy.split("; "), [
      "default-src 'none'",
      `script-src ${hash(parts("script")[0]![1]!)}`,
      `style-src ${hash(parts("style")[0]![1]!)}`,
      "connect-src 'self'",
      "img-src data:",
      "base-uri 'none'",
      "form-action 'none'",
      "frame-ancestors 'none'",
    ]);
  });

  test("never turns text into markup or code", () => {
    assert.doesNotMatch(page.html, /innerHTML|outerHTML|insertAdjacentHTML|\beval\(|new Function/);
  });

  test("fits the budget of the firmware", () => {
    const size = gzipSync(page.html).length;
    assert.ok(size < kBudgetBytes, `${size} bytes`);
  });

  test("code that would end its own tag is refused", () => {
    const template = "<style></style><script></script>";
    assert.equal(inline(template, "a{}", "let x=1"), "<style>a{}</style><script>let x=1</script>");
    // Signs that replace() would read as orders.
    assert.equal(inline(template, "", "'$&$1'"), "<style></style><script>'$&$1'</script>");
    for (const [style, script] of [
      ["", "'</script>'"],
      ["", "'</SCRIPT '"],
      ["", "'<!--'"],
      ["a::after{content:'</style>'}", ""],
    ] as const) {
      assert.throws(() => inline(template, style, script), /tag/, style + script);
    }
    assert.throws(() => inline("<style></style>", "", ""), /place/);
  });
});
