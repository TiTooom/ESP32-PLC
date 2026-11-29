// The bench of a code box: the box alone in a program of its own, simulated, with its
// inputs set by hand. No screen here.
import { compile } from "../compiler/compile.ts";
import type { VariablePlace } from "../compiler/compile.ts";
import type { CodeBox, Element, Project, Variable, VariableType } from "../model/project.ts";
import type { ProjectError } from "../model/project_check.ts";
import { Simulation } from "../sim/simulation.ts";

const kInstance = "bench";

const bits = new Int32Array(1);
const real = new Float32Array(bits.buffer);

// True if a value may be given to a pin of this type.
function holds(type: VariableType, value: number | boolean): boolean {
  if (type === "BOOL") return typeof value === "boolean";
  if (typeof value !== "number" || !Number.isFinite(value)) return false;
  if (type === "REAL") return Number.isFinite(Math.fround(value));
  if (!Number.isInteger(value)) return false;
  if (type === "INT") return value >= -32768 && value <= 32767;
  return value >= (type === "TIME" ? 0 : -2147483648) && value <= 2147483647;
}

// The program that calls a box once at each scan: each wired pin has a variable, and the
// power of an action is one more.
function programOf(box: CodeBox): Project {
  const wired = box.pins.filter((pin) => pin.direction !== "memory");
  const variables: Variable[] = wired.map((pin, i) => ({ name: `v${i}`, type: pin.type }));
  variables.push({ name: "power", type: "BOOL" }, { name: "spare", type: "BOOL" });
  const action = box.kind === "action";
  // The first boolean input of a function or a block takes the power of the network.
  const powered = action
    ? -1
    : wired.findIndex((pin) => pin.direction === "in" && pin.type === "BOOL");
  const pins = Object.fromEntries(
    wired.flatMap((pin, i) => (i === powered ? [] : [[pin.name, `v${i}`]])),
  );
  const call: Element = { kind: "block", type: box.name, name: kInstance, pins };
  const contact = action ? "power" : powered < 0 ? null : `v${powered}`;
  const logic: Element =
    contact === null
      ? call
      : { kind: "series", items: [{ kind: "contact", operand: contact }, call] };
  return {
    format: 1,
    name: "Bench",
    board: "bench",
    variables,
    programs: [
      {
        name: "Bench",
        language: "ladder",
        networks: [{ logic, outputs: [{ kind: "coil", target: "spare" }] }],
      },
    ],
    boxes: [box],
  };
}

export class Bench {
  readonly simulation = new Simulation();
  errors: ProjectError[] = [];
  active = false; // an action is activated
  private box: CodeBox | null = null;
  private places = new Map<string, VariablePlace>(); // of each pin, by name
  private power: VariablePlace | null = null;
  // The variable that feeds each input, written before each scan.
  private feeds: (readonly [string, VariableType, VariablePlace])[] = [];
  // The values set by hand, by pin name; they stay when the box changes.
  private readonly values = new Map<string, number | boolean>();

  load(box: CodeBox): void {
    if (box === this.box) return;
    // Nothing set or run on a box goes to another one.
    if (this.box !== null && this.box.name !== box.name) {
      this.values.clear();
      this.active = false;
      this.simulation.load(null);
    }
    this.box = box;
    const result = compile(programOf(box));
    this.errors = result.errors;
    const wired = box.pins.filter((pin) => pin.direction !== "memory");
    const held = result.binary === null ? {} : result.instances.get(kInstance)!;
    this.places = new Map(Object.entries(held));
    this.power = result.places.get("power") ?? null;
    this.feeds = wired.flatMap((pin, i) =>
      pin.direction === "in" && result.binary !== null
        ? [[pin.name, pin.type, result.places.get(`v${i}`)!] as const]
        : [],
    );
    this.simulation.load(result.binary);
    this.apply();
  }

  // The value set by hand on an input, zero or false without any.
  given(pin: string): number | boolean {
    const type = this.box?.pins.find((held) => held.name === pin)?.type;
    const value = this.values.get(pin);
    if (type === undefined || value === undefined || !holds(type, value)) {
      return type === "BOOL" ? false : 0;
    }
    return value;
  }

  // Ignored if the type of the input cannot hold the value.
  set(pin: string, value: number | boolean): void {
    const type = this.box?.pins.find((held) => held.name === pin)?.type;
    if (type === undefined || !holds(type, value)) return;
    this.values.set(pin, value);
    this.apply();
  }

  activate(on: boolean): void {
    this.active = on;
    this.apply();
  }

  // The value of a pin or of a memory value after the latest scan.
  value(pin: string): number | boolean | undefined {
    const place = this.places.get(pin);
    const type = this.box?.pins.find((held) => held.name === pin)?.type;
    if (place === undefined || type === undefined) return undefined;
    const [read] = this.simulation.values([`${place.area}${place.index}`]) ?? [];
    if (read === undefined) return undefined;
    if (type === "BOOL") return read !== 0;
    if (type !== "REAL") return read;
    bits[0] = read;
    return real[0];
  }

  private apply(): void {
    const write = (place: VariablePlace, value: number) =>
      this.simulation.set(`${place.area}${place.index}`, value);
    for (const [name, type, place] of this.feeds) {
      const value = Number(this.given(name));
      if (type === "REAL") {
        real[0] = value;
        write(place, bits[0]!);
      } else write(place, value);
    }
    if (this.power !== null) write(this.power, Number(this.active));
  }
}
