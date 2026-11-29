// The help of the page: the same in both languages, and true to what the page does.
import assert from "node:assert/strict";
import { test } from "node:test";

import { kStandardBlocks } from "../src/compiler/catalog.ts";
import { kChartKeys } from "../src/grafcet/view.ts";
import { isFault, parseCondition } from "../src/model/condition.ts";
import { kHelp, kTopics } from "../src/ui/help_text.ts";
import type { HelpPage } from "../src/ui/help_text.ts";
import { kLanguages } from "../src/ui/text.ts";

const rows = (page: HelpPage) => page.parts.flatMap((part) => (Array.isArray(part) ? part : []));
const words = (page: HelpPage) =>
  [page.title, ...page.parts.flatMap((part) => (Array.isArray(part) ? part.flat() : [part]))];

test("every topic exists in each language, built the same way", () => {
  assert.ok(kTopics.length > 10);
  for (const language of kLanguages) {
    assert.deepEqual(Object.keys(kHelp[language]).sort(), [...kTopics].sort(), language);
  }
  for (const topic of kTopics) {
    const shape = (page: HelpPage) =>
      page.parts.map((part) => (Array.isArray(part) ? part.length : "text"));
    for (const language of kLanguages) {
      const page = kHelp[language][topic];
      assert.deepEqual(shape(page), shape(kHelp.en[topic]), `${language}.${topic}`);
      for (const text of words(page)) assert.notEqual(text.trim(), "", `${language}.${topic}`);
    }
  }
});

test("the conditions given as examples can be read", () => {
  for (const language of kLanguages) {
    // The first column of the table of the forms; several forms stand apart by commas.
    const forms = rows(kHelp[language].conditions).flatMap(([form]) => form.split(", "));
    assert.ok(forms.length > 10);
    for (const form of forms) {
      assert.equal(isFault(parseCondition(form)), false, `${language}: ${form}`);
    }
  }
});

test("every block of the board is explained", () => {
  for (const language of kLanguages) {
    const named = rows(kHelp[language].blocks).map(([name]) => name);
    assert.deepEqual(named, kStandardBlocks.map((block) => block.type));
  }
});

test("the keys of the tools are those of the page", () => {
  for (const language of kLanguages) {
    const keys = (topic: "ladder" | "grafcet") =>
      rows(kHelp[language][topic]).flatMap(([name]) => /\(([A-Z])\)$/.exec(name)?.[1] ?? []);
    assert.deepEqual(keys("ladder"), ["C", "X", "K", "F", "B", "N", "S", "R"]);
    assert.deepEqual(
      keys("grafcet"),
      Object.values(kChartKeys).map(([, key]) => key.toUpperCase()),
    );
  }
});
