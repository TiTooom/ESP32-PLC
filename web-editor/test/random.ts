// Repeatable random numbers and random networks for the tests.
import type { Coil, Element, Network } from "../src/model/project.ts";

export function randomFrom(seed: number): (limit: number) => number {
  let state = seed >>> 0 || 1;
  return (limit) => {
    state ^= state << 13;
    state ^= state >>> 17;
    state ^= state << 5;
    state >>>= 0;
    return state % limit;
  };
}

// A network as the editor keeps it: no series within a series, no parallel within a
// parallel, no group of one.
export function randomNetwork(random: (limit: number) => number): Network {
  let count = 0;
  const leaf = (): Element => {
    const operand = `v${count++}`;
    switch (random(6)) {
      case 0:
        return { kind: "compare", op: "<", left: operand, right: 3 };
      case 1:
        return {
          kind: "block",
          type: "TON",
          name: operand,
          pins: random(2) ? { PT: 5, ET: "x" } : { PT: 5 },
        };
      default:
        return { kind: "contact", operand };
    }
  };
  const element = (depth: number, within: "series" | "parallel" | null): Element => {
    const roll = depth > 3 ? 0 : random(6);
    if (roll === 1 && within !== "series") {
      return {
        kind: "series",
        items: Array.from({ length: 2 + random(2) }, () => element(depth + 1, "series")),
      };
    }
    if (roll === 2 && within !== "parallel") {
      return {
        kind: "parallel",
        branches: Array.from({ length: 2 + random(2) }, () =>
          random(8) === 0 ? { kind: "series", items: [] } : element(depth + 1, "parallel"),
        ),
      };
    }
    return leaf();
  };
  const outputs: Coil[] = Array.from({ length: 1 + random(3) }, (_, i) => ({
    kind: "coil",
    target: `out${i}`,
    ...(random(3) === 0 ? { when: element(1, null) } : {}),
  }));
  return {
    logic: random(10) === 0 ? { kind: "series", items: [] } : element(0, null),
    outputs,
  };
}
