// The small drawings on the buttons of the editor.
import type { ChartTool } from "../grafcet/edit.ts";
import { svg } from "./dom.ts";
import type { Tool } from "./editor.ts";

export type Icon =
  | Tool
  | ChartTool
  | "addChart"
  | "simulate"
  | "undo"
  | "redo"
  | "delete"
  | "add"
  | "up"
  | "down"
  | "close"
  | "transfer"
  | "load"
  | "run"
  | "stop"
  | "acknowledge";

const kContact = "M1 12 H8 M8 5 V19 M16 5 V19 M16 12 H23";
const kCoil = "M1 12 H6 M9 5 Q3 12 9 19 M15 5 Q21 12 15 19 M18 12 H23";

// The lines of each icon, and the letters on it.
const kIcons: Record<Icon, [path: string, letters?: string]> = {
  contact: [kContact],
  contactOff: [`${kContact} M7 18 L17 6`],
  coil: [kCoil],
  coilOff: [`${kCoil} M9 17 L15 7`],
  set: [kCoil, "S"],
  reset: [kCoil, "R"],
  block: ["M1 12 H5 M5 4 H19 V20 H5 Z M19 12 H23", "FB"],
  compare: ["M1 12 H4 M4 6 H20 V18 H4 Z M20 12 H23", "<>"],
  undo: ["M9 5 L4 10 L9 15 M4 10 H14 Q20 10 20 15 Q20 19 15 19"],
  redo: ["M15 5 L20 10 L15 15 M20 10 H10 Q4 10 4 15 Q4 19 9 19"],
  delete: ["M5 7 H19 M9 7 V4 H15 V7 M7 7 L8 20 H16 L17 7 M10 10 V17 M14 10 V17"],
  add: ["M12 5 V19 M5 12 H19"],
  up: ["M6 14 L12 8 L18 14"],
  down: ["M6 10 L12 16 L18 10"],
  close: ["M6 6 L18 18 M18 6 L6 18"],
  transfer: ["M12 16 V4 M7 9 L12 4 L17 9 M4 17 V20 H20 V17"],
  load: ["M12 4 V16 M7 11 L12 16 L17 11 M4 17 V20 H20 V17"],
  run: ["M8 5 L19 12 L8 19 Z"],
  stop: ["M6 6 H18 V18 H6 Z"],
  acknowledge: ["M5 13 L10 18 L19 6"],
  step: ["M12 1 V6 M6 6 H18 V18 H6 Z M12 18 V23"],
  choice: ["M12 2 V7 M5 7 H19 M5 7 V22 M19 7 V22 M2 15 H8 M16 15 H22"],
  parallel: ["M12 2 V6 M2 6 H22 M2 10 H22 M6 10 V22 M18 10 V22"],
  jump: ["M12 3 V19 M6 13 L12 20 L18 13"],
  action: ["M1 12 H6 M6 6 H23 V18 H6 Z M10 12 H19"],
  addChart: ["M4 3 H14 V13 H4 Z M9 13 V20 M17 13 V23 M12 18 H22"],
  simulate: ["M3 4 H21 V17 H3 Z M8 21 H16 M12 17 V21 M10 8 L15 10.5 L10 13 Z"],
};

export function icon(name: Icon): SVGElement {
  const [path, letters] = kIcons[name];
  return svg(
    "svg",
    { viewBox: "0 0 24 24", width: 24, height: 24, class: "icon", "aria-hidden": "true" },
    svg("path", { d: path }),
    ...(letters === undefined
      ? []
      : [svg("text", { x: 12, y: 15.5, "text-anchor": "middle" }, letters)]),
  );
}
