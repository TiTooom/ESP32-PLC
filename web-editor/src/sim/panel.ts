// The panel of the simulation: its commands, the inputs of the board to click and its
// outputs to watch. Every text goes in as text.
import { h } from "../ladder/dom.ts";
import type { Child } from "../ladder/dom.ts";
import type { Editor } from "../ladder/editor.ts";
import type { Words } from "../ladder/fields.ts";
import type { TextKey } from "../ui/text.ts";
import { helpButton } from "../ui/help.ts";
import type { FaultCode } from "./machine.ts";
import type { Simulation } from "./simulation.ts";

export interface PanelActions {
  run(): void; // or pause
  step(): void;
  restart(): void;
  input(index: number, on: boolean): void;
}

// What each fault is called on screen.
export const kFaultTexts: Record<FaultCode, TextKey> = {
  divisionByZero: "faultDivision",
  invalidReal: "faultReal",
  loopLimit: "faultLoop",
  internal: "faultInternal",
};

const seconds = (ms: number) => (ms / 1000).toFixed(2);

// The name of the variable on a point of the board, after its address.
function named(editor: Editor, address: string): string {
  const held = editor.project.variables.find((v) => v.address === address);
  return held === undefined ? address : `${address} ${held.name}`;
}

export function simulationPanel(
  say: Words,
  editor: Editor,
  simulation: Simulation,
  actions: PanelActions,
): HTMLElement {
  const { inputs, outputs } = editor.context.board;
  const command = (name: string, label: string, press: () => void, enabled = true) =>
    h(
      "button",
      {
        type: "button",
        class: "command",
        "data-action": name,
        disabled: !enabled,
        onclick: press,
      },
      label,
    );
  const going = simulation.ready && simulation.fault === null;
  const points = (count: number, made: (i: number) => Child) =>
    Array.from({ length: count }, (_, i) => made(i));
  return h(
    "section",
    { class: "sim", "data-key": "sim" },
    h(
      "div",
      { class: "line" },
      h("strong", {}, say("simTitle")),
      helpButton("simulation"),
      command(
        "sim-run",
        say(simulation.running ? "simPause" : "simRun"),
        () => actions.run(),
        going,
      ),
      command("sim-step", say("simStep"), () => actions.step(), going),
      command("sim-restart", say("simRestart"), () => actions.restart()),
      h("span", { class: "time" }, say("simTime", { seconds: seconds(simulation.time) })),
      h(
        "span",
        { class: "warning", role: "status" },
        simulation.refused
          ? say("simRefused")
          : !simulation.ready
            ? say("fixErrors")
            : simulation.fault === null
              ? ""
              : say("simFault", { code: say(kFaultTexts[simulation.fault]) }),
      ),
    ),
    h(
      "div",
      { class: "line" },
      h("span", {}, say("simInputs")),
      ...points(inputs, (i) =>
        h(
          "button",
          {
            type: "button",
            class: "point",
            "data-sim-input": i,
            "aria-pressed": simulation.input(i) ? "true" : "false",
            onclick: () => actions.input(i, !simulation.input(i)),
          },
          named(editor, `%I${i}`),
        ),
      ),
    ),
    h(
      "div",
      { class: "line" },
      h("span", {}, say("simOutputs")),
      ...points(outputs, (i) =>
        h(
          "span",
          {
            class: simulation.output(i) ? "point lamp on" : "point lamp",
            "data-sim-output": i,
          },
          named(editor, `%Q${i}`),
        ),
      ),
    ),
  );
}

// Brings what changes at each scan up to date, leaving the rest of the panel as it is.
export function paintPanel(say: Words, root: Element, simulation: Simulation): void {
  const time = root.querySelector(".sim .time");
  if (time !== null) {
    time.textContent = say("simTime", { seconds: seconds(simulation.time) });
  }
  for (const lamp of root.querySelectorAll<HTMLElement>("[data-sim-output]")) {
    lamp.classList.toggle("on", simulation.output(Number(lamp.dataset.simOutput)));
  }
}
