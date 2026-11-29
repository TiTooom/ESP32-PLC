// The blocks a program may use, as the board publishes them (GET /api/catalog).
import { kLimits } from "./binary.ts";

export type PinType = "BOOL" | "INT" | "DINT" | "REAL" | "TIME" | "STRING";

export interface PinInfo {
  name: string;
  type: PinType;
  direction: "in" | "out";
}

export interface BlockType {
  key: number;
  version: number;
  type: string; // the name of the block type
  instance?: string; // of a component of the board
  action?: boolean; // a code box that runs while it has power
  pins: PinInfo[]; // numbered from 0, in this order
}

const kPinTypes: readonly unknown[] = ["BOOL", "INT", "DINT", "REAL", "TIME", "STRING"];

// True if a value has the form of a catalog: it comes from the board.
export function isCatalog(value: unknown): value is BlockType[] {
  const whole = (n: unknown, high: number) =>
    Number.isInteger(n) && (n as number) >= 0 && (n as number) <= high;
  const object = (v: unknown): v is Record<string, unknown> =>
    typeof v === "object" && v !== null;
  const pin = (p: unknown) =>
    object(p) &&
    typeof p.name === "string" &&
    kPinTypes.includes(p.type) &&
    (p.direction === "in" || p.direction === "out");
  const block = (b: unknown) =>
    object(b) &&
    whole(b.key, 0xffffffff) &&
    whole(b.version, 0xffff) &&
    typeof b.type === "string" &&
    (b.instance === undefined || typeof b.instance === "string") &&
    Array.isArray(b.pins) &&
    b.pins.length <= kLimits.pins &&
    Array.from(b.pins).every(pin);
  return Array.isArray(value) && Array.from(value).every(block);
}

const input = (name: string, type: PinType = "BOOL"): PinInfo => ({ name, type, direction: "in" });
const output = (name: string, type: PinType = "BOOL"): PinInfo => ({
  name,
  type,
  direction: "out",
});

function standard(key: number, type: string, pins: PinInfo[]): BlockType {
  return { key, version: 1, type, pins };
}

const timer = [input("IN"), input("PT", "TIME"), output("Q"), output("ET", "TIME")];
const edge = [input("CLK"), output("Q")];

// The standard blocks of the engine (docs/program-format.md).
export const kStandardBlocks: BlockType[] = [
  standard(1, "TON", timer),
  standard(2, "TOF", timer),
  standard(3, "TP", timer),
  standard(4, "CTU", [
    input("CU"),
    input("R"),
    input("PV", "DINT"),
    output("Q"),
    output("CV", "DINT"),
  ]),
  standard(5, "CTD", [
    input("CD"),
    input("LD"),
    input("PV", "DINT"),
    output("Q"),
    output("CV", "DINT"),
  ]),
  standard(6, "R_TRIG", edge),
  standard(7, "F_TRIG", edge),
  standard(8, "SR", [input("S1"), input("R"), output("Q1")]),
  standard(9, "RS", [input("S"), input("R1"), output("Q1")]),
];
