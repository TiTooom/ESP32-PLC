// Builds programs of the firmware for the PC. Needs g++ (or the compiler named by the CXX
// variable).
import { execFileSync, spawnSync } from "node:child_process";
import { mkdirSync, readdirSync, renameSync, rmSync, statSync } from "node:fs";
import { join } from "node:path";
import { fileURLToPath } from "node:url";

const root = fileURLToPath(new URL("../../", import.meta.url));
const buildFolder = join(root, "web-editor", "build");
const compiler = process.env.CXX ?? "g++";

export const compilerFound = spawnSync(compiler, ["--version"]).status === 0;

// The program tests/cross/<name>.cpp with these layers of firmware/lib/, built if it is
// older than what it is made of. Returns its path.
export function buildNative(name: string, layers: string[]): string {
  const program = join(buildFolder, process.platform === "win32" ? `${name}.exe` : name);
  const includes = layers.map((layer) => join(root, "firmware", "lib", layer, "src"));
  const common = join(root, "tests", "common");
  const sources = [
    join(root, "tests", "cross", `${name}.cpp`),
    ...[...includes.map((folder) => join(folder, "plc")), common].flatMap((folder) =>
      readdirSync(folder).map((file) => join(folder, file)),
    ),
  ];
  const upToDate = () => {
    const built = statSync(program, { throwIfNoEntry: false })?.mtimeMs ?? 0;
    return sources.every((file) => statSync(file).mtimeMs < built);
  };
  if (upToDate()) return program;

  mkdirSync(buildFolder, { recursive: true });
  const fresh = `${program}.${process.pid}`;
  execFileSync(
    compiler,
    [
      "-std=c++17",
      "-Wall",
      "-Wextra",
      "-O1",
      "-static",
      ...includes.map((folder) => `-I${folder}`),
      ...sources.filter((file) => file.endsWith(".cpp")),
      "-o",
      fresh,
    ],
    { stdio: "pipe" },
  );
  try {
    renameSync(fresh, program);
  } catch (error) {
    // The test files run side by side: another one built it, and may be running it.
    rmSync(fresh, { force: true });
    if (!upToDate()) throw error;
  }
  return program;
}
