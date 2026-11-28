// The texts of the page, in both languages.
import assert from "node:assert/strict";
import { test } from "node:test";
import { errorText, kErrorTexts, kLanguages, kTexts, pickLanguage, text } from "../src/ui/text.ts";

test("every text exists in each language, with the same places to fill", () => {
  const keys = Object.keys(kTexts.en).sort();
  for (const language of kLanguages) {
    assert.deepEqual(Object.keys(kTexts[language]).sort(), keys, language);
    for (const [key, value] of Object.entries(kTexts[language])) {
      assert.notEqual(value.trim(), "", `${language}.${key}`);
      const places = (words: string) => (words.match(/\{\w+\}/g) ?? []).sort();
      assert.deepEqual(
        places(value),
        places(kTexts.en[key as keyof typeof kTexts.en]),
        `${language}.${key}`,
      );
    }
  }
});

test("every error has a text in each language", () => {
  const codes = Object.keys(kErrorTexts.en).sort();
  assert.ok(codes.includes("tooDeep") && codes.includes("badCatalog"));
  for (const language of kLanguages) {
    assert.deepEqual(Object.keys(kErrorTexts[language]).sort(), codes, language);
    for (const code of codes) assert.notEqual(errorText(language, code as any).trim(), "");
  }
});

test("places are filled", () => {
  assert.equal(text("en", "wait", { seconds: 30 }).includes("30"), true);
  assert.equal(text("fr", "wait", { seconds: 30 }).includes("30"), true);
  assert.equal(/\{\w+\}/.test(text("fr", "wait", { seconds: 30 })), false);
});

test("the language chosen, else that of the browser, else English", () => {
  assert.equal(pickLanguage("fr", ["en-GB"]), "fr");
  assert.equal(pickLanguage("en", ["fr-FR"]), "en");
  assert.equal(pickLanguage(null, ["fr-CH", "en"]), "fr");
  assert.equal(pickLanguage(null, ["de-DE", "en-US", "fr"]), "en");
  assert.equal(pickLanguage(null, ["de-DE", "fr-FR"]), "fr");
  assert.equal(pickLanguage(null, ["de-DE"]), "en");
  assert.equal(pickLanguage(null, []), "en");
  assert.equal(pickLanguage("toString", []), "en");
});
