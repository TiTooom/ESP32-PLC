// The engine of the firmware, built for the PC and run on a program binary: what the
// compiler writes is judged by what will execute it.
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { buildNative } from "./native.ts";

export { compilerFound } from "./native.ts";

const buildEngine = () => buildNative("engine_runner", ["core", "ports"]);

// One scan: the time that passes before it, the inputs set, and what must then be read.
export interface Step {
  ms?: number; // 10 by default
  set?: Record<string, number | boolean>;
  expect?: Record<string, number | boolean>;
  state?: "RUN" | "STOP" | "FAULT"; // RUN by default
}

// The standard blocks as the engine registers them.
export function engineCatalog(): unknown {
  const runner = buildEngine();
  return JSON.parse(execFileSync(runner, ["--catalog"], { encoding: "utf8", timeout: 20000 }));
}

// What the engine answers to a binary: its refusal, or null once every step has been
// checked.
export function runOnEngine(binary: Uint8Array, steps: Step[] = []): string | null {
  const runner = buildEngine();
  const folder = mkdtempSync(join(tmpdir(), "plc-"));
  try {
    const file = join(folder, "program.bin");
    writeFileSync(file, binary);
    const script = steps.map((step) => {
      const set = Object.entries(step.set ?? {}).map(([name, value]) => `${name}=${Number(value)}`);
      const asked = Object.keys(step.expect ?? {}).map((name) => `?${name}`);
      return [step.ms ?? 10, ...set, ...asked].join(" ");
    });
    const output = execFileSync(runner, [file], {
      input: script.map((line) => `${line}\n`).join(""),
      encoding: "utf8",
      timeout: 20000,
    });
    const [first, ...answers] = output.trim().split(/\r?\n/);
    if (first !== "loaded") return first ?? "";
    assert.equal(answers.length, steps.length, "one answer per step");
    steps.forEach((step, i) => {
      const [state, ...values] = answers[i]!.split(" ");
      assert.equal(state, step.state ?? "RUN", `state at step ${i}`);
      Object.entries(step.expect ?? {}).forEach(([name, expected], j) => {
        assert.equal(Number(values[j]), Number(expected), `${name} at step ${i}`);
      });
    });
    return null;
  } finally {
    rmSync(folder, { recursive: true, force: true });
  }
}
