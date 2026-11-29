// A program run in the browser as the board would run it: one scan every period, inputs set
// by hand. No screen here.
import { Fault, Machine } from "./machine.ts";
import type { FaultCode } from "./machine.ts";
import { readProgram } from "./read.ts";

export const kPeriodMs = 10; // between two scans

export class Simulation {
  fault: FaultCode | null = null;
  running = false;
  refused = false; // the program holds what the simulator does not have
  time = 0; // of the run, in milliseconds
  private machine: Machine | null = null;
  private binary: Uint8Array | null = null;
  private started = false; // a run has begun since the program or the restart
  private readonly inputs: boolean[] = []; // as set by hand, whatever the program

  // True once a program is there to run.
  get ready(): boolean {
    return this.machine !== null;
  }

  // Takes the program to run, or null without any. Another one starts from the beginning,
  // as a transfer does; the inputs stay as set.
  load(binary: Uint8Array | null): void {
    if (binary === this.binary) return;
    const same =
      binary !== null &&
      this.binary !== null &&
      binary.length === this.binary.length &&
      binary.every((byte, i) => byte === this.binary![i]);
    if (same) {
      this.binary = binary;
      return;
    }
    // Nothing of the former program stays, whatever happens next.
    this.machine = null;
    this.refused = false;
    if (binary !== null) {
      try {
        this.machine = new Machine(readProgram(binary));
      } catch (error) {
        if (!(error instanceof RangeError)) throw error;
        this.refused = true;
      }
    }
    this.binary = binary;
    if (this.machine === null) this.running = false;
    this.begin();
  }

  // Back to the start of a run, stopped.
  restart(): void {
    this.running = false;
    this.begin();
  }

  run(): void {
    if (this.ready && this.fault === null) this.running = true;
  }

  pause(): void {
    this.running = false;
  }

  // One scan, running or not.
  step(): void {
    const { machine } = this;
    if (machine === null || this.fault !== null) return;
    this.inputs.forEach((on, i) => (machine.inputs[i] = Number(on)));
    this.time += kPeriodMs;
    this.started = true;
    try {
      machine.run(this.time);
    } catch (error) {
      if (!(error instanceof Fault)) throw error;
      this.fault = error.code;
      this.running = false;
    }
  }

  // The scans of a lapse of time, while running.
  advance(ms: number): void {
    for (let passed = 0; passed < ms && this.running; passed += kPeriodMs) this.step();
  }

  input(index: number): boolean {
    return this.inputs[index] === true;
  }

  setInput(index: number, on: boolean): void {
    this.inputs[index] = on;
    // Read at once on the drawing, even while stopped.
    if (this.machine !== null) this.machine.inputs[index] = Number(on);
  }

  // What an output of the board would be: at rest unless a run is under way.
  output(index: number): boolean {
    if (!this.started || this.fault !== null) return false;
    return this.machine?.read(`Q${index}`) === 1;
  }

  // The values of these addresses, as the live view of a board gives them, or null before
  // any scan.
  values(addresses: string[]): number[] | null {
    const { machine } = this;
    if (machine === null || !this.started) return null;
    return addresses.map((address) => machine.read(address));
  }

  private begin(): void {
    this.machine?.reset();
    this.inputs.forEach((on, i) => {
      if (this.machine !== null) this.machine.inputs[i] = Number(on);
    });
    this.fault = null;
    this.time = 0;
    this.started = false;
  }
}
