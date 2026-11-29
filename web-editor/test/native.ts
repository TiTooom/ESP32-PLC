// Builds programs of the firmware for the PC. Needs g++ (or the compiler named by the CXX
// variable).
import { execFileSync, spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readdirSync, renameSync, rmSync, statSync } from "node:fs";
import { join } from "node:path";
import { fileURLToPath } from "node:url";

const root = fileURLToPath(new URL("../../", import.meta.url));
const buildFolder = join(root, "web-editor", "build");
const compiler = process.env.CXX ?? "g++";

export const compilerFound = spawnSync(compiler, ["--version"]).status === 0;

// The program tests/cross/<name>.cpp with these layers of firmware/lib/, built if what it
// is made of has changed. Returns its path. Each state of the sources has its own file: a
// program still running, as that of a preview left open, is never written over.
export function buildNative(name: string, layers: string[]): string {
  const includes = layers.map((layer) => join(root, "firmware", "lib", layer, "src"));
  const common = join(root, "tests", "common");
  const sources = [
    join(root, "tests", "cross", `${name}.cpp`),
    ...[...includes.map((folder) => join(folder, "plc")), common].flatMap((folder) =>
      readdirSync(folder).map((file) => join(folder, file)),
    ),
  ];
  const stamp = createHash("sha256");
  for (const file of sources) stamp.update(`${file} ${statSync(file).mtimeMs};`);
  const built = `${name}-${stamp.digest("hex").slice(0, 12)}`;
  const program = join(buildFolder, process.platform === "win32" ? `${built}.exe` : built);
  if (existsSync(program)) return program;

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
    if (!existsSync(program)) throw error;
  }
  // Former builds are removed, but for those still running.
  for (const file of readdirSync(buildFolder)) {
    if (!file.startsWith(`${name}-`) || file.startsWith(built)) continue;
    try {
      rmSync(join(buildFolder, file), { force: true });
    } catch {
      // In use.
    }
  }
  return program;
}
