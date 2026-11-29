// The ladder program that a test knows it holds.
import type { LadderProgram, Program } from "../src/model/project.ts";

export function ladder(program: Program): LadderProgram {
  if (program.language !== "ladder") throw new Error("not a ladder program");
  return program;
}
