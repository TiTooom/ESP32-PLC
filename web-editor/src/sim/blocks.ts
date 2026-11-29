// The standard blocks, as the engine runs them (firmware/lib/core/src/plc/
// standard_blocks.cpp). The tests compare both.

// What an instance keeps; all zero at first.
export interface BlockState {
  start: number; // of a timing, in milliseconds
  phase: number; // of a timer
  former: boolean; // the input of the former call
  count: number; // of a counter
  q: boolean; // of a latch
}

export const newState = (): BlockState => ({
  start: 0,
  phase: 0,
  former: false,
  count: 0,
  q: false,
});

// Works the block out from its pins, inputs first, at a time in milliseconds.
export type BlockStep = (state: BlockState, pins: Int32Array, now: number) => void;

const kIdle = 0;
const kArmed = 1; // TOF only: IN is true
const kTiming = 2;
const kDone = 3;
const kMax = 2147483647;
const kMin = -2147483648;

// The preset of a timer: never negative.
const preset = (pins: Int32Array) => Math.max(pins[1]!, 0);

// Ends an expired delay and gives the elapsed time, never above the preset. The time
// counter may wrap.
function advance(state: BlockState, wanted: number, now: number): number {
  if (state.phase === kTiming) {
    const elapsed = (now - state.start) >>> 0;
    if (elapsed < wanted) return elapsed;
    state.phase = kDone;
  }
  return state.phase === kDone ? wanted : 0;
}

function start(state: BlockState, now: number): void {
  state.phase = kTiming;
  state.start = now;
}

function outputs(pins: Int32Array, q: boolean, elapsed: number): void {
  pins[2] = q ? 1 : 0;
  pins[3] = elapsed;
}

const ton: BlockStep = (state, pins, now) => {
  if (pins[0] === 0) state.phase = kIdle;
  else if (state.phase === kIdle) start(state, now);
  const elapsed = advance(state, preset(pins), now);
  outputs(pins, state.phase === kDone, elapsed);
};

const tof: BlockStep = (state, pins, now) => {
  if (pins[0] !== 0) state.phase = kArmed;
  else if (state.phase === kArmed) start(state, now); // falling edge
  const elapsed = advance(state, preset(pins), now);
  outputs(pins, state.phase === kArmed || state.phase === kTiming, elapsed);
};

const tp: BlockStep = (state, pins, now) => {
  const wanted = preset(pins);
  const input = pins[0] !== 0;
  const rising = input && !state.former;
  state.former = input;
  // An expired pulse ends first, so an edge seen on that scan starts the next one.
  let elapsed = advance(state, wanted, now);
  if (rising && state.phase !== kTiming) {
    start(state, now);
    elapsed = advance(state, wanted, now); // PT = 0: done at once
  }
  if (!input && state.phase === kDone) {
    state.phase = kIdle;
    elapsed = 0;
  }
  outputs(pins, state.phase === kTiming, elapsed);
};

// A counter: CU or CD, R or LD, PV, then Q and CV.
const counter =
  (down: boolean): BlockStep =>
  (state, pins) => {
    const input = pins[0] !== 0;
    const rising = input && !state.former;
    state.former = input;
    if (pins[1] !== 0) state.count = down ? pins[2]! : 0;
    else if (rising && state.count !== (down ? kMin : kMax)) state.count += down ? -1 : 1;
    const done = down ? state.count <= 0 : state.count >= pins[2]!;
    pins[3] = done ? 1 : 0;
    pins[4] = state.count;
  };

// An edge detector: CLK, then Q. CLK starts false.
const edge =
  (falling: boolean): BlockStep =>
  (state, pins) => {
    const clock = pins[0] !== 0;
    pins[1] = clock !== state.former && clock !== falling ? 1 : 0;
    state.former = clock;
  };

// A latch: set, reset, then Q1.
const latch =
  (setWins: boolean): BlockStep =>
  (state, pins) => {
    const set = pins[0] !== 0;
    const reset = pins[1] !== 0;
    state.q = setWins ? set || (!reset && state.q) : !reset && (set || state.q);
    pins[2] = state.q ? 1 : 0;
  };

// By the key of the block type, version 1.
export const kBlockSteps: ReadonlyMap<number, BlockStep> = new Map([
  [1, ton],
  [2, tof],
  [3, tp],
  [4, counter(false)],
  [5, counter(true)],
  [6, edge(false)],
  [7, edge(true)],
  [8, latch(true)],
  [9, latch(false)],
]);
