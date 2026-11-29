// The project that the page holds between two loads.
import { kProjectFormat } from "../model/project.ts";
import type { Network, Program, Project } from "../model/project.ts";
import { checkShape } from "../model/project_check.ts";

export const emptyNetwork = (): Network => ({
  logic: { kind: "series", items: [] },
  outputs: [{ kind: "coil", target: "" }],
});

export const emptyProgram = (name: string): Program => ({
  name,
  language: "ladder",
  networks: [emptyNetwork()],
});

export const emptyChart = (name: string, step: number): Program => ({
  name,
  language: "grafcet",
  chart: [{ kind: "step", number: step, initial: true }],
});

export function newProject(board: string): Project {
  return {
    format: kProjectFormat,
    name: "Project",
    board,
    variables: [],
    programs: [emptyProgram("Program1")],
  };
}

// Where the browser keeps texts; it may refuse to.
export interface Keeper {
  getItem(key: string): string | null;
  setItem(key: string, value: string): void;
  removeItem(key: string): void;
}

export interface Draft {
  project: Project;
  // "unreadable": what was kept could not be used, and is kept apart. "notKept": the
  // program is lost when the page closes.
  warning(): "unreadable" | "notKept" | null;
  save(project: Project): void;
}

const kApart = 10; // texts set apart for a board

// Keeps a text under a name that holds no other one. Throws if there is none left.
function setApart(keeper: Keeper, name: string, text: string): void {
  for (let number = 1; number <= kApart; number++) {
    const key = number === 1 ? name : `${name}-${number}`;
    const held = keeper.getItem(key);
    if (held === text) return;
    if (held === null) return keeper.setItem(key, text);
  }
  throw new Error("no place left");
}

// The program kept for a board, and the way to keep it. keeper: asked at each use, as a
// browser may refuse even to give it. board: its profile; unit: the board itself.
export function openDraft(keeper: () => Keeper, board: string, unit = ""): Draft {
  const profile = `plc.draft.${board}`;
  const key = unit === "" ? profile : `${profile}.${unit}`;
  let text: string | null = null;
  let warning: "unreadable" | "notKept" | null = null;
  let writable = true;
  let former = false; // kept for the profile only, as programs first were
  try {
    text = keeper().getItem(key);
    if (text === null && key !== profile) {
      text = keeper().getItem(profile);
      former = text !== null;
    }
  } catch {
    // What may be there must not be written over.
    writable = false;
    warning = "notKept";
  }
  const { project, unreadable } = readDraft(text, board);
  if (unreadable) {
    warning = "unreadable";
    try {
      setApart(keeper(), `${key}.unreadable`, text!);
    } catch {
      writable = false;
      warning = "notKept";
    }
  }
  // It goes to the first board that asks for it.
  if (former && !unreadable) {
    try {
      keeper().setItem(key, text!);
      keeper().removeItem(profile);
    } catch {
      warning = "notKept";
    }
  }
  return {
    project,
    warning: () => warning,
    save(next) {
      if (!writable) return;
      try {
        keeper().setItem(key, JSON.stringify(next));
        if (warning === "notKept") warning = null;
      } catch {
        warning = "notKept";
      }
    },
  };
}

const distinct = (programs: Program[]) =>
  new Set(programs.map((program) => program.name.toLowerCase())).size === programs.length;

// A value as the project of the editor of a board, or null: its form cannot be held, or
// it was made for another board.
export function acceptProject(
  value: unknown,
  board: string,
): { project: Project | null; otherBoard: boolean } {
  if (checkShape(value).length === 0) {
    const project = value as Project;
    if (project.board !== board) return { project: null, otherBoard: true };
    // The editor tells programs apart by their names, and shows one at least.
    if (distinct(project.programs)) {
      const programs =
        project.programs.length > 0 ? project.programs : [emptyProgram("Program1")];
      return { project: { ...project, programs }, otherBoard: false };
    }
  }
  return { project: null, otherBoard: false };
}

// text: what was kept, or null. unreadable: something was kept that cannot be used, for
// this board.
export function readDraft(
  text: string | null,
  board: string,
): { project: Project; unreadable: boolean } {
  if (text !== null) {
    let value: unknown;
    try {
      value = JSON.parse(text);
    } catch {
      value = null;
    }
    const { project } = acceptProject(value, board);
    if (project !== null) return { project, unreadable: false };
  }
  return { project: newProject(board), unreadable: text !== null };
}
