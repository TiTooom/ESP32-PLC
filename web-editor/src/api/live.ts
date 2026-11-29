// The live values of the board (docs/api.md, "Live values"): one channel, opened again
// when what is watched changes.

// The part of a WebSocket that is used.
export interface LiveSocket {
  onopen: (() => void) | null;
  onmessage: ((event: { data: unknown }) => void) | null;
  onclose: (() => void) | null;
  send(text: string): void;
  close(): void;
}

export interface Timers {
  later(run: () => void, ms: number): number;
  cancel(id: number): void;
}

// "off": nothing asked. "waiting": no value yet. "on": values arrive. "lost": given up
// until resume().
export type LiveState = "off" | "waiting" | "on" | "lost";

const kRetries = 3; // after a channel closed, without a value in between
const kRetryMs = 2000; // times the number of the try
const kStaleMs = 3000; // without a frame, the values shown are withdrawn
// A channel that brought values for this long was a good one. Shorter, and taken away
// again and again, as by another page, it is given up too.
const kSettledMs = 10000;

const kTimers: Timers = {
  later: (run, ms) => setTimeout(run, ms) as unknown as number,
  cancel: (id) => clearTimeout(id),
};

export class Live {
  state: LiveState = "off";
  private readonly connect: () => LiveSocket;
  private readonly token: () => string | null;
  private readonly told: (values: number[] | null) => void;
  private readonly timers: Timers;
  private wanted: string[] = [];
  private socket: LiveSocket | null = null;
  private failures = 0;
  private retry: number | null = null;
  private stale: number | null = null;
  private settled: number | null = null;

  // told: the values in the order asked, or null when there are none to show.
  constructor(
    connect: () => LiveSocket,
    token: () => string | null,
    told: (values: number[] | null) => void,
    timers: Timers = kTimers,
  ) {
    this.connect = connect;
    this.token = token;
    this.told = told;
    this.timers = timers;
  }

  // Addresses as the board names them ("I0", "D3"); none closes the channel.
  watch(addresses: string[]): void {
    if (addresses.join(" ") === this.wanted.join(" ")) return;
    this.wanted = [...addresses];
    this.failures = 0;
    this.open();
  }

  resume(): void {
    this.failures = 0;
    this.open();
  }

  private open(): void {
    this.drop();
    this.state = this.wanted.length === 0 ? "off" : "waiting";
    this.told(null);
    const token = this.token();
    if (this.wanted.length === 0) return;
    if (token === null) {
      // Forgotten, so that the same request opens once logged in again.
      this.wanted = [];
      this.state = "off";
      return;
    }
    const asked = this.wanted;
    let socket: LiveSocket;
    try {
      socket = this.connect();
    } catch {
      this.state = "lost";
      return;
    }
    this.socket = socket;
    // A socket given up may still have an event waiting.
    const present = () => this.socket === socket;
    socket.onopen = () => {
      if (present()) socket.send(JSON.stringify({ token, watch: asked.join(" ") }));
    };
    socket.onmessage = ({ data }) => {
      if (!present()) return;
      const values = valuesOf(data, asked.length);
      if (values === null) return;
      this.settled ??= this.timers.later(() => (this.failures = 0), kSettledMs);
      this.state = "on";
      this.forget("stale");
      this.stale = this.timers.later(() => {
        this.state = "waiting";
        this.told(null);
      }, kStaleMs);
      this.told(values);
    };
    socket.onclose = () => {
      if (!present()) return;
      this.drop();
      if (++this.failures > kRetries) this.state = "lost";
      else {
        this.state = "waiting";
        this.retry = this.timers.later(() => this.open(), kRetryMs * this.failures);
      }
      this.told(null);
    };
  }

  private forget(timer: "retry" | "stale" | "settled"): void {
    const id = this[timer];
    if (id !== null) this.timers.cancel(id);
    this[timer] = null;
  }

  // Leaves the present channel, which has nothing more to say.
  private drop(): void {
    this.forget("retry");
    this.forget("stale");
    this.forget("settled");
    const socket = this.socket;
    if (socket === null) return;
    this.socket = null;
    socket.onopen = socket.onmessage = socket.onclose = null;
    socket.close();
  }
}

// The values of a frame, or null if it is not one of what was asked.
function valuesOf(data: unknown, count: number): number[] | null {
  if (typeof data !== "string") return null;
  let frame: unknown;
  try {
    frame = JSON.parse(data);
  } catch {
    return null;
  }
  const values = (frame as { values?: unknown } | null)?.values;
  if (!Array.isArray(values) || values.length !== count) return null;
  return values.every((value) => Number.isInteger(value)) ? (values as number[]) : null;
}
