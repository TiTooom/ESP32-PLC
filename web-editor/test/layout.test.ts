// The drawing of a network: its wires must join what the network joins, and nothing else.
import assert from "node:assert/strict";
import { test } from "node:test";
import { pathText } from "../src/ladder/edit.ts";
import { layout } from "../src/ladder/layout.ts";
import type { Box, Drawing } from "../src/ladder/layout.ts";
import type { Element, Network } from "../src/model/project.ts";
import { randomFrom, randomNetwork } from "./random.ts";

class Sets {
  private readonly parent = new Map<string, string>();
  find(key: string): string {
    const parent = this.parent.get(key) ?? key;
    if (parent === key) return key;
    const root = this.find(parent);
    this.parent.set(key, root);
    return root;
  }
  join(a: string, b: string): void {
    this.parent.set(this.find(a), this.find(b));
  }
}

const inPort = (box: Box) => `${box.x},${box.line}`;
const outPort = (box: Box) => `${box.x + box.w},${box.line}`;

// Which ports the drawing joins: those lying on a same wire. A wire box is a wire.
function drawn(drawing: Drawing): Sets {
  const sets = new Sets();
  const points = new Map<string, [number, number]>();
  const point = (x: number, y: number) => points.set(`${x},${y}`, [x, y]);
  for (const box of drawing.boxes) {
    point(box.x, box.line);
    point(box.x + box.w, box.line);
  }
  for (const wire of drawing.wires) {
    point(wire.x1, wire.y1);
    point(wire.x2, wire.y2);
  }
  for (const { x1, y1, x2, y2 } of drawing.wires) {
    assert.ok(x1 === x2 || y1 === y2, "a wire runs straight");
    assert.ok(x1 <= x2 && y1 <= y2);
    const on = [...points].filter(([, [x, y]]) => x >= x1 && x <= x2 && y >= y1 && y <= y2);
    for (const [key] of on) sets.join(key, on[0]![0]);
  }
  for (const box of drawing.boxes) {
    if (box.kind === "wire") sets.join(inPort(box), outPort(box));
  }
  return sets;
}

// Which ports the network joins.
function meant(network: Network): { sets: Sets; ports: Map<string, [string, string]> } {
  const sets = new Sets();
  const ports = new Map<string, [string, string]>(); // by path: node before, node after
  let nodes = 0;
  const fresh = () => `n${nodes++}`;
  const walk = (element: Element, path: (string | number)[], from: string, to: string) => {
    if (element.kind === "series" && element.items.length > 0) {
      let left = from;
      element.items.forEach((item, i) => {
        const right = i === element.items.length - 1 ? to : fresh();
        walk(item, [...path, "items", i], left, right);
        left = right;
      });
    } else if (element.kind === "parallel") {
      element.branches.forEach((branch, i) => walk(branch, [...path, "branches", i], from, to));
    } else {
      if (element.kind === "series") sets.join(from, to);
      ports.set(pathText(path), [from, to]);
    }
  };
  const middle = fresh();
  walk(network.logic, ["logic"], "left", middle);
  network.outputs.forEach((output, i) => {
    let before = middle;
    if (output.when !== undefined) {
      before = fresh();
      walk(output.when, ["outputs", i, "when"], middle, before);
    }
    ports.set(`outputs[${i}]`, [before, "right"]);
  });
  return { sets, ports };
}

function judge(network: Network, drawing: Drawing, where: string): void {
  const lines = drawn(drawing);
  const wanted = meant(network);
  const boxes = new Map(drawing.boxes.map((box) => [pathText(box.path), box]));
  assert.equal(boxes.size, drawing.boxes.length, where);
  assert.deepEqual([...boxes.keys()].sort(), [...wanted.ports.keys()].sort(), where);

  const ends: [string, string, string][] = [
    // port of the drawing, node of the network, for the message
    [`0,${drawing.boxes[0]!.line}`, "left", "left rail"],
    [`${drawing.width},${drawing.boxes[0]!.line}`, "right", "right rail"],
  ];
  for (const [path, [from, to]] of wanted.ports) {
    const box = boxes.get(path)!;
    ends.push([inPort(box), from, `${path} in`], [outPort(box), to, `${path} out`]);
  }
  for (const [port, node, name] of ends) {
    for (const [otherPort, otherNode, otherName] of ends) {
      assert.equal(
        lines.find(port) === lines.find(otherPort),
        wanted.sets.find(node) === wanted.sets.find(otherNode),
        `${where}: ${name} and ${otherName}`,
      );
    }
  }

  for (const [i, box] of drawing.boxes.entries()) {
    assert.ok(box.x >= 0 && box.y >= 0, where);
    assert.ok(box.x + box.w <= drawing.width && box.y + box.h <= drawing.height, where);
    assert.ok(box.line > box.y && box.line < box.y + box.h, where);
    for (const other of drawing.boxes.slice(i + 1)) {
      const apart =
        box.x + box.w <= other.x ||
        other.x + other.w <= box.x ||
        box.y + box.h <= other.y ||
        other.y + other.h <= box.y;
      assert.ok(apart, `${where}: ${pathText(box.path)} over ${pathText(other.path)}`);
    }
    // No wire crosses a box.
    for (const wire of drawing.wires) {
      const through =
        wire.x2 > box.x && wire.x1 < box.x + box.w && wire.y2 > box.y && wire.y1 < box.y + box.h;
      assert.ok(!through, `${where}: a wire through ${pathText(box.path)}`);
    }
  }
}

test("the wires of random networks join what the networks join", () => {
  for (let round = 0; round < 600; round++) {
    const network = randomNetwork(randomFrom(round + 1));
    judge(network, layout(network), `round ${round}`);
  }
});

test("the coils stand at the right rail, which a minimum width moves", () => {
  const network: Network = {
    logic: { kind: "contact", operand: "a" },
    outputs: [{ kind: "coil", target: "q" }],
  };
  const wide = layout(network, 900);
  assert.equal(wide.width, 900);
  judge(network, wide, "wide");
  const coil = wide.boxes.find((box) => box.kind === "coil")!;
  assert.equal(coil.x + coil.w, 900);
});

test("groups cover what they hold", () => {
  const network: Network = {
    logic: {
      kind: "series",
      items: [
        { kind: "contact", operand: "a" },
        {
          kind: "parallel",
          branches: [
            { kind: "contact", operand: "b" },
            { kind: "contact", operand: "c" },
          ],
        },
      ],
    },
    outputs: [{ kind: "coil", target: "q" }],
  };
  const drawing = layout(network);
  const group = drawing.groups.find((found) => pathText(found.path) === "logic.items[1]")!;
  for (const box of drawing.boxes.filter((b) => pathText(b.path).startsWith("logic.items[1]"))) {
    assert.ok(box.x >= group.x && box.x + box.w <= group.x + group.w);
    assert.ok(box.y >= group.y && box.y + box.h <= group.y + group.h);
  }
});
