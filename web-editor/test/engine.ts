// The engine of the firmware, built for the PC and run on a program binary: what the
// compiler writes is judged by what will execute it. Needs g++ (or the compiler named by
// the CXX variable).
import assert from "node:assert/strict";
import { execFileSync, spawnSync } from "node:child_process";
import { mkdirSync, mkdtempSync, readdirSync, renameSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { fileURLToPath } from "node:url";

const root = fileURLToPath(new URL("../../", import.meta.url));
const core = join(root, "firmware", "lib", "core", "src");
const ports = join(root, "firmware", "lib", "ports", "src");
const runnerSource = join(root, "tests", "cross", "engine_runner.cpp");
const buildFolder = join(root, "web-editor", "build");
const runner = join(buildFolder, process.platform === "win32" ? "engine_runner.exe" : "engine_runner");
const compiler = process.env.CXX ?? "g++";

export const compilerFound = spawnSync(compiler, ["--version"]).status === 0;

function sources(): string[] {
  const files = [join(core, "plc"), join(ports, "plc")].flatMap((folder) =>
    readdirSync(folder).map((name) => join(folder, name)),
  );
  return [...files, runnerSource, join(root, "tests", "common", "fake_ports.h")];
}

function upToDate(): boolean {
  const built = statSync(runner, { throwIfNoEntry: false })?.mtimeMs ?? 0;
  return sources().every((file) => statSync(file).mtimeMs < built);
}

// Builds the runner if it is older than what it is made of.
export function buildEngine(): void {
  if (upToDate()) return;
  mkdirSync(buildFolder, { recursive: true });
  const fresh = `${runner}.${process.pid}`;
  execFileSync(
    compiler,
    [
      "-std=c++17",
      "-Wall",
      "-Wextra",
      "-O1",
      "-static",
      `-I${core}`,
      `-I${ports}`,
      runnerSource,
      ...sources().filter((file) => file.endsWith(".cpp") && file !== runnerSource),
      "-o",
      fresh,
    ],
    { stdio: "pipe" },
  );
  try {
    renameSync(fresh, runner);
  } catch (error) {
    // The test files run side by side: another one built it, and may be running it.
    rmSync(fresh, { force: true });
    if (!upToDate()) throw error;
  }
}

// One scan: the time that passes before it, the inputs set, and what must then be read.
export interface Step {
  ms?: number; // 10 by default
  set?: Record<string, number | boolean>;
  expect?: Record<string, number | boolean>;
  state?: "RUN" | "STOP" | "FAULT"; // RUN by default
}

// The standard blocks as the engine registers them.
export function engineCatalog(): unknown {
  buildEngine();
  return JSON.parse(execFileSync(runner, ["--catalog"], { encoding: "utf8", timeout: 20000 }));
}

// What the engine answers to a binary: its refusal, or null once every step has been
// checked.
export function runOnEngine(binary: Uint8Array, steps: Step[] = []): string | null {
  buildEngine();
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
