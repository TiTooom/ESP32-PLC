// The project as the board keeps it.
import assert from "node:assert/strict";
import { test } from "node:test";
import { gzipSync } from "node:zlib";
import { kMaxProjectBytes, packProject, unpackProject } from "../src/model/project_file.ts";
import { selfHold } from "./examples.ts";

const text = (value: unknown) => new TextEncoder().encode(JSON.stringify(value));

test("a project is packed small and read back as it was", async () => {
  const project = selfHold();
  const packed = await packProject(project as any);
  assert.deepEqual([...packed.slice(0, 2)], [0x1f, 0x8b]);
  assert.ok(packed.length < text(project).length);
  assert.deepEqual(await unpackProject(packed), project);
});

test("a project sent as plain text is read too", async () => {
  assert.deepEqual(await unpackProject(text(selfHold())), selfHold());
});

test("what is not a project text gives nothing, and never throws", async () => {
  const packed = await packProject(selfHold() as any);
  for (const bytes of [
    new Uint8Array(),
    new Uint8Array([0x1f, 0x8b]),
    packed.slice(0, packed.length - 8),
    new Uint8Array([0x1f, 0x8b, 8, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9]),
    text("a text").slice(0, 3),
    new Uint8Array([0xff, 0xfe, 0x00]),
    new Uint8Array(gzipSync("{broken")),
  ]) {
    assert.equal(await unpackProject(bytes), undefined, String(bytes.slice(0, 6)));
  }
});

// A few bytes can stand for a great many.
test("a file that would grow without end is given up", async () => {
  const bomb = new Uint8Array(gzipSync(`"${"a".repeat(20_000_000)}"`));
  assert.ok(bomb.length < kMaxProjectBytes);
  assert.equal(await unpackProject(bomb), undefined);
});
