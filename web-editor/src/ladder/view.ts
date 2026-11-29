// The editor on screen: the project on the left, the page chosen there in the middle, the
// errors below. A tool is chosen, then a place of a drawing, and the names are typed on the
// element. Every text goes in as text. The drawing of a chart is in grafcet/view.ts.
import type { Status } from "../api/client.ts";
import type { Live } from "../api/live.ts";
import { Bench } from "../boxes/bench.ts";
import { boxPage, offsetOf, paintBench } from "../boxes/view.ts";
import type { ChartTool } from "../grafcet/edit.ts";
import type { ChartZone } from "../grafcet/layout.ts";
import { chartPlace, chartSection, isChartTool, kChartKeys } from "../grafcet/view.ts";
import { paintChart } from "../grafcet/watch.ts";
import { networksOf } from "../model/project.ts";
import type { ProjectError } from "../model/project_check.ts";
import { paintPanel, simulationPanel } from "../sim/panel.ts";
import { Simulation } from "../sim/simulation.ts";
import { helpButton } from "../ui/help.ts";
import { errorText, text } from "../ui/text.ts";
import type { Language, TextKey } from "../ui/text.ts";
import { h, update } from "./dom.ts";
import type { Child } from "./dom.ts";
import { drawNetwork, kMargin, paint } from "./draw.ts";
import type { Marks, Offer } from "./draw.ts";
import { innermost, nodeAt, pathText, within } from "./edit.ts";
import type { Node, Path } from "./edit.ts";
import { isOutputTool } from "./editor.ts";
import type { Editor, Tool } from "./editor.ts";
import { field, select } from "./fields.ts";
import type { Words } from "./fields.ts";
import { icon } from "./icons.ts";
import type { Icon } from "./icons.ts";
import { layout } from "./layout.ts";
import type { Online } from "./online.ts";
import { popover } from "./popover.ts";
import { variables } from "./variables.ts";
import { reading, watched } from "./watch.ts";
import type { Watched } from "./watch.ts";
import { zonesOf } from "./zones.ts";
import type { Zone } from "./zones.ts";

const kMinWidth = 640; // of a network drawing, in a page too narrow for it
const kBesideRung = 76; // what a line takes beside its drawing
const kForm = 264; // the width of a form
const kTickMs = 100; // between two paintings of a simulation that runs

// The tools, with their key; null parts those of elements from those of outputs.
const kTools: ([Tool, TextKey, string] | null)[] = [
  ["contact", "toolContact", "c"],
  ["contactOff", "toolContactOff", "x"],
  ["compare", "toolCompare", "k"],
  ["block", "toolBlock", "f"],
  null,
  ["coil", "toolCoil", "b"],
  ["coilOff", "toolCoilOff", "n"],
  ["set", "toolSet", "s"],
  ["reset", "toolReset", "r"],
];

type Page = "program" | "variables" | "board" | "box";

export interface EditorView {
  element: HTMLElement;
  draw(language: Language): void;
  // card: about the board, shown on its page. status: the latest, null without an answer.
  show(card: HTMLElement, status: Status | null): void;
  leave(): void; // when the screen of the board is left: nothing stays pending
  close(): void; // once the view is dropped
}

// What the page of the board shows under its card.
export interface BoardExtra {
  element: HTMLElement;
  shown(): void; // each time the page is seen, to read what it needs
}

// warning: what to say about the keeping of the program, if anything. connect: gives what
// works the board, told how to say that something changed. listen: gives the channel of
// the live values, told where to bring them.
export function createEditorView(
  editor: Editor,
  warning: () => TextKey | null,
  connect: (changed: () => void) => Online,
  listen: (told: (values: number[] | null) => void) => Live,
  extra: BoardExtra,
): EditorView {
  // What is drawn here, and the card of the board, which others fill.
  const boardPlace = h("div", { class: "board-page", hidden: true });
  const element = h("div", { class: "editor" }, h("div"), boardPlace);
  let language: Language = "en";
  let seen = ""; // the latest status, to draw only what changed
  let page: Page = "program";
  let tool: Tool | ChartTool | null = null;
  let blockType = editor.context.blocks[0]?.type ?? "";
  let rung: number | null = null; // whose buttons show
  let editing: string | null = null; // the place whose names are being typed
  let focusDue = false; // that of a form just opened
  let dragged: { network: number; path: Path } | null = null;
  let asked: Watched | null = null; // what the live view asks for
  let values: number[] | null = null; // its latest answer
  let drawnState = "off"; // of the live view, as the bar shows it
  const simulation = new Simulation();
  let simulating = false; // the drawing shows the simulation, not the board
  let ticking: ReturnType<typeof setInterval> | null = null;
  let boxShown = 0; // the code box of the page "box"
  let bench = new Bench(); // that of the box shown
  let words: Words = (key, values) => text(language, key, values);
  let drawnRoom = 0; // the width of the page the drawings were made for
  // What is left of the list, whatever the page shown.
  const room = () => {
    const tree = element.querySelector<HTMLElement>(".tree");
    return tree === null ? 0 : element.clientWidth - tree.offsetWidth;
  };
  // The drawings follow the width of the page.
  const resized = new ResizeObserver(() =>
    requestAnimationFrame(() => {
      if (element.isConnected && room() !== drawnRoom) draw();
    }),
  );
  resized.observe(element);

  const draw = () => {
    const say: Words = (key, values) => text(language, key, values);
    words = say;
    // A box that is gone leaves its page.
    if (page === "box" && editor.project.boxes?.[boxShown] === undefined) {
      page = "program";
      dropBench();
    }
    // A form belongs to the place it was opened on.
    if (editing !== null && editing !== place()) editing = null;
    boardPlace.hidden = page !== "board";
    drawnRoom = room();
    update(element.firstElementChild!, whole(say));
    for (const placed of element.querySelectorAll<HTMLElement>("[data-x]")) {
      placed.style.left = `${placed.dataset.x}px`;
      placed.style.top = `${placed.dataset.y}px`;
      // The line makes room under its drawing for the whole form.
      const sheet = placed.parentElement!;
      const over = placed.offsetTop + placed.offsetHeight - sheet.offsetHeight;
      if (over > 0) sheet.style.marginBottom = `${over + 8}px`;
    }
    const first = element.querySelector<HTMLInputElement>(".popover input");
    if (focusDue && first !== null) {
      focusDue = false;
      first.focus();
      first.select();
    }
    follow();
    showValues();
  };

  // Values are asked for only while the drawing shows the very program of the board.
  function follow(): void {
    if (simulating) {
      // The program shown here, as the board would get it.
      simulation.load(editor.binary());
      asked =
        page === "program"
          ? watched(editor.project.programs[editor.program]!, editor.places(), Infinity)
          : null;
      live.watch([]);
      clock(); // the program may just have stopped running
      return;
    }
    const wanted =
      page === "program" &&
      element.isConnected &&
      !document.hidden &&
      online.sync === "same";
    asked = wanted
      ? watched(editor.project.programs[editor.program]!, editor.places())
      : null;
    live.watch(asked?.addresses ?? []);
  }

  // Puts the latest values on the boxes drawn, or takes them away.
  function showValues(): void {
    const given = simulating
      ? asked === null
        ? null
        : simulation.values(asked.addresses)
      : values;
    const read =
      given !== null && asked !== null && given.length === asked.operands.length
        ? reading(editor.project.variables, asked.operands, given)
        : null;
    const program = editor.project.programs[editor.program]!;
    if (program.language === "grafcet") return paintChart(element, program.chart, read);
    const { networks } = program;
    for (const rung of element.querySelectorAll<HTMLElement>("[data-network]")) {
      const network = networks[Number(rung.dataset.network)];
      if (network === undefined) continue;
      const nodes = new Map<string, Node>();
      for (const { path } of layout(network).boxes) {
        nodes.set(pathText(path), nodeAt(network, path)!);
      }
      for (const box of rung.querySelectorAll<SVGElement>("g.box")) {
        const node = nodes.get(box.dataset.path!);
        if (node !== undefined) paint(box, node, read);
      }
    }
  }

  function told(next: number[] | null): void {
    // A view that is not on screen needs no value.
    if (next !== null && !element.isConnected) return live.watch([]);
    values = next;
    if (live.state !== drawnState) {
      drawnState = live.state;
      queueMicrotask(draw);
    } else {
      showValues();
    }
  }
  // Runs the scans of the time that passes, while the simulation runs and is seen.
  function tick(): void {
    if (!element.isConnected || !going()) return halt();
    let stopped = false;
    for (const run of [simulating ? simulation : null, shownBench()?.simulation]) {
      if (!run?.running) continue;
      run.advance(kTickMs);
      stopped ||= !run.running;
    }
    if (stopped) {
      clock();
      return draw(); // a fault
    }
    paintPanel(words, element, simulation);
    paintBench(words, element, bench);
    showValues();
  }

  // The bench runs only while its box is seen.
  const shownBench = () => (page === "box" ? bench : null);
  const going = () =>
    (simulating && simulation.running) || shownBench()?.simulation.running === true;

  // Keeps the clock going only while there is something to run.
  function clock(): void {
    if (going()) {
      ticking ??= setInterval(tick, kTickMs);
    } else if (ticking !== null) {
      clearInterval(ticking);
      ticking = null;
    }
  }

  function halt(): void {
    simulation.pause();
    bench.simulation.pause();
    clock();
  }

  // What was set and run on the bench is given up.
  function dropBench(): void {
    bench.simulation.pause();
    bench = new Bench();
  }

  // Shows the page of a box, with a bench of its own.
  function openBox(index: number): void {
    if (index !== boxShown) dropBench();
    boxShown = index;
    page = "box";
    tool = null;
    editing = null;
  }

  // A command of the panel of the simulation.
  function simulate(change: () => void): void {
    change();
    clock();
    draw();
  }

  const panelActions = {
    run: () =>
      simulate(() => (simulation.running ? simulation.pause() : simulation.run())),
    step: () => simulate(() => simulation.step()),
    restart: () => simulate(() => simulation.restart()),
    input: (index: number, on: boolean) => simulate(() => simulation.setInput(index, on)),
  };

  const benchActions = {
    run: () =>
      simulate(() =>
        bench.simulation.running ? bench.simulation.pause() : bench.simulation.run(),
      ),
    step: () => simulate(() => bench.simulation.step()),
    restart: () => simulate(() => bench.simulation.restart()),
    activate: (on: boolean) => simulate(() => bench.activate(on)),
    set: (pin: string, value: number | boolean) => simulate(() => bench.set(pin, value)),
  };

  const live = listen(told);
  const online = connect(draw);
  editor.listen(draw);

  // The selected place, as one text. None for several items.
  function place(): string | null {
    const { selection, program, part } = editor;
    if (part !== null) return `${program}/${pathText(part)}`;
    return selection === null || selection.to !== undefined
      ? null
      : `${program}/${selection.network}/${pathText(selection.path)}`;
  }

  // What moves elements closes the form first: another one could take its place.
  function act(change: () => void): void {
    editing = null;
    change();
  }

  function open(): void {
    editing = place();
    focusDue = true;
    draw();
  }

  // Leaving a form by Escape keeps nothing of the field being typed.
  function shut(drop: boolean): void {
    const typed = document.activeElement;
    if (drop && typed instanceof HTMLInputElement && typed.closest(".popover") !== null) {
      typed.value = typed.getAttribute("data-value") ?? typed.value;
    }
    editing = null;
    draw();
  }

  function take(wanted: Tool | ChartTool | null): void {
    tool = tool === wanted ? null : wanted;
    editing = null;
    draw();
  }

  // Puts the tool in hand on a place, then puts it down.
  function put(network: number, zone: Zone, from?: Path): void {
    const used = tool;
    if (used === null || isChartTool(used)) return;
    const before = editor.project;
    editing = null;
    const named = editor.place(used, network, zone, blockType, from);
    // A tool that did nothing stays in hand.
    if (named || editor.project !== before) tool = null;
    rung = null;
    if (named) open();
    else draw();
  }

  // The same on a chart.
  function putChart(zone: ChartZone): void {
    const used = tool;
    if (used === null || !isChartTool(used)) return;
    const before = editor.project;
    editing = null;
    const typed = editor.placeChart(used, zone);
    if (editor.project !== before) tool = null;
    if (typed) open();
    else draw();
  }

  function chart(say: Words, errors: ProjectError[]): HTMLElement[] {
    return chartSection(say, editor, errors, {
      tool: tool !== null && isChartTool(tool) ? tool : null,
      editing,
      room: drawnRoom,
      take,
      put: putChart,
      pick: (path) => editor.pickPart(path),
      open,
      close: () => shut(false),
      remove: () => act(() => editor.remove()),
    });
  }

  const iconButton = (
    name: Icon,
    label: string,
    action: string,
    press: () => void,
    enabled = true,
  ) =>
    h(
      "button",
      {
        type: "button",
        "data-action": action,
        title: label,
        "aria-label": label,
        disabled: !enabled,
        onclick: press,
      },
      icon(name),
    );

  // The buttons that work the board.
  function commands(say: Words): HTMLElement[] {
    const command = (name: "load" | "transfer" | "run" | "stop" | "acknowledge", key: TextKey) =>
      iconButton(
        name,
        say(key),
        name,
        () => {
          if (name === "stop") void online.stop();
          else if (name === "acknowledge") void online.acknowledge();
          else online.ask(name);
        },
        online.can(name),
      );
    return [
      command("load", "actionLoad"),
      command("transfer", "actionTransfer"),
      command("run", "actionRun"),
      command("stop", "actionStop"),
      ...(online.status?.state === "FAULT" ? [command("acknowledge", "actionAcknowledge")] : []),
    ];
  }

  // What is asked to be confirmed, with what it will do.
  function confirmation(say: Words): HTMLElement | null {
    const { pending, status, board } = online;
    if (pending === null) return null;
    const named = { board: board.name, unit: board.unit };
    const words =
      pending === "transfer"
        ? [
            say("confirmTransfer", named),
            status?.state === "STOP" ? "" : say("confirmStops"),
          ]
        : pending === "run"
          ? [say("confirmRun", named), online.sync === "same" ? "" : say("confirmDiffers")]
          : [say("confirmLoad", named)];
    return h(
      "div",
      { class: "confirm", role: "alertdialog", "data-key": pending },
      h("span", {}, words.filter((part) => part !== "").join(" ")),
      h(
        "button",
        { type: "button", "data-action": "confirm", onclick: () => void online.confirm() },
        say(pending === "transfer" ? "actionTransfer" : pending === "run" ? "actionRun" : "actionLoad"),
      ),
      h(
        "button",
        { type: "button", "data-action": "cancel", onclick: () => online.cancel() },
        say("cancel"),
      ),
    );
  }

  function top(say: Words, errors: ProjectError[]): HTMLElement {
    const kept = warning();
    const { status, notice, sync } = online;
    const state = status === null ? say("noAnswer") : say(status.state);
    const bad = status === null || status.state === "FAULT";
    return h(
      "div",
      { class: "top" },
      iconButton(
        "undo",
        `${say("undo")} (Ctrl+Z)`,
        "undo",
        () => act(() => editor.undo()),
        editor.canUndo,
      ),
      iconButton(
        "redo",
        `${say("redo")} (Ctrl+Y)`,
        "redo",
        () => act(() => editor.redo()),
        editor.canRedo,
      ),
      h("span", { class: "gap" }),
      ...commands(say),
      helpButton("transfer"),
      h("span", { class: "gap" }),
      h(
        "button",
        {
          type: "button",
          "data-action": "simulate",
          title: say("simulate"),
          "aria-pressed": simulating ? "true" : "false",
          onclick: () => {
            simulating = !simulating;
            if (simulating) simulation.restart();
            else halt();
            draw();
          },
        },
        icon("simulate"),
        say("simulate"),
      ),
      h("span", { class: "gap" }),
      h(
        "span",
        { class: errors.length === 0 ? "count" : "count warning" },
        say(errors.length === 0 ? "noError" : "errorTitle", { count: errors.length }),
      ),
      h(
        "span",
        { class: "refused warning", role: "alert" },
        editor.refused === null ? "" : errorText(language, editor.refused),
      ),
      h(
        "span",
        { class: "removed warning", role: "status" },
        editor.removed.length === 0
          ? ""
          : say("alsoRemoved", { steps: editor.removed.join(", ") }),
      ),
      h("span", { class: "draft warning" }, kept === null ? "" : say(kept)),
      h(
        "span",
        { class: notice?.bad ? "outcome warning" : "outcome", role: "status" },
        online.busy
          ? say("working")
          : notice === null
            ? ""
            : say(notice.key) + (notice.detail === undefined ? "" : ` (${notice.detail})`),
      ),
      live.state === "lost"
        ? h(
            "button",
            { type: "button", class: "live", "data-action": "live", onclick: () => live.resume() },
            say("liveResume"),
          )
        : h(
            "span",
            { class: live.state === "on" ? "live live-on" : "live" },
            live.state !== "on" ? "" : say(asked?.truncated ? "liveSome" : "liveOn"),
          ),
      h(
        "span",
        { class: sync === "same" ? "sync" : "sync warning" },
        sync === null
          ? ""
          : say(sync === "same" ? "syncSame" : sync === "none" ? "syncNone" : "syncDiffers"),
      ),
      h("span", { class: bad ? "state warning" : "state", role: "status" }, state),
    );
  }

  function tree(say: Words, errors: ProjectError[]): HTMLElement {
    const { project, program } = editor;
    const go = (wanted: Page) => {
      page = wanted;
      tool = null;
      editing = null;
      draw();
      if (wanted === "board") extra.shown();
    };
    // A program, with its rank in the order they run. The one shown can be renamed,
    // moved and removed.
    const listed = (name: string, i: number) => {
      const shown = page === "program" && i === program;
      const faulty = errors.some((error) => error.program === name);
      const rank = h("span", { class: "rank" }, String(i + 1));
      const charted = project.programs[i]!.language === "grafcet";
      const language = h(
        "span",
        { class: "language", title: charted ? "GRAFCET" : "Ladder" },
        charted ? "G" : "L",
      );
      if (!shown) {
        return h(
          "li",
          { "data-program": i, class: faulty ? "faulty" : "" },
          rank,
          language,
          h(
            "button",
            {
              type: "button",
              onclick: () => {
                rung = null;
                editor.selectProgram(i);
                go("program");
              },
            },
            name,
          ),
        );
      }
      const last = project.programs.length - 1;
      return h(
        "li",
        { "data-program": i, class: faulty ? "shown faulty" : "shown" },
        rank,
        language,
        field("program-name", name, say("programName"), (typed) =>
          editor.renameProgram(typed.trim()),
        ),
        h(
          "div",
          { class: "moves" },
          iconButton(
            "up",
            say("runEarlier"),
            "program-up",
            () => act(() => editor.moveProgram(-1)),
            i > 0,
          ),
          iconButton(
            "down",
            say("runLater"),
            "program-down",
            () => act(() => editor.moveProgram(1)),
            i < last,
          ),
          iconButton(
            "close",
            say("removeProgram"),
            "remove-program",
            () => editor.removeProgram(),
            last > 0,
          ),
        ),
      );
    };
    const entry = (wanted: Page, label: string) =>
      h(
        "button",
        {
          type: "button",
          class: "entry",
          "data-page": wanted,
          "aria-current": page === wanted ? "page" : "false",
          onclick: () => go(wanted),
        },
        label,
      );
    return h(
      "nav",
      { class: "tree" },
      h(
        "div",
        { class: "head" },
        h("span", { title: say("runOrder") }, say("programs")),
        helpButton("programs"),
        iconButton("add", say("addProgram"), "add-program", () => {
          page = "program";
          rung = null;
          tool = null;
          editor.addProgram();
        }),
        iconButton("addChart", say("addChart"), "add-chart", () => {
          page = "program";
          rung = null;
          tool = null;
          editor.addProgram("grafcet");
        }),
      ),
      h("ul", {}, ...project.programs.map((found, i) => listed(found.name, i))),
      h("p", { class: "order" }, say("runOrder")),
      h(
        "div",
        { class: "head" },
        h("span", {}, say("boxes")),
        helpButton("boxes"),
        iconButton("add", say("addBox"), "add-box", () => {
          editor.addBox();
          dropBench();
          openBox(editor.project.boxes!.length - 1);
          draw();
        }),
      ),
      h(
        "ul",
        {},
        ...(project.boxes ?? []).map((box, i) =>
          h(
            "li",
            { class: errors.some((error) => error.box === box.name) ? "faulty" : "" },
            h(
              "button",
              {
                type: "button",
                "data-box": i,
                "aria-current": page === "box" && boxShown === i ? "page" : "false",
                onclick: () => {
                  openBox(i);
                  draw();
                },
              },
              box.name,
            ),
          ),
        ),
      ),
      entry("variables", `${say("variables")} (${project.variables.length})`),
      entry("board", say("boardPage")),
    );
  }

  function palette(say: Words): HTMLElement {
    const tools: Child[] = kTools.map((entry) => {
      if (entry === null) return h("span", { class: "gap" });
      const [name, key, letter] = entry;
      const label = `${say(key)} (${letter.toUpperCase()})`;
      return h(
        "button",
        {
          type: "button",
          "data-tool": name,
          title: label,
          "aria-label": label,
          "aria-pressed": tool === name ? "true" : "false",
          onclick: () => take(name),
        },
        icon(name),
      );
    });
    // The type of block goes with its tool.
    const types = editor.blockTypes().map((block) => block.type);
    // A box renamed or removed leaves the list: the tool takes what the list then shows.
    if (!types.includes(blockType)) blockType = types[0] ?? "";
    tools.splice(
      4,
      0,
      select(
        "blockType",
        blockType,
        say("blockType"),
        types.map((type) => [type, type]),
        (chosen) => (blockType = chosen),
      ),
    );
    return h(
      "div",
      { class: "palette", role: "toolbar" },
      ...tools,
      h("span", { class: "gap" }),
      iconButton(
        "delete",
        `${say("delete")} (Del)`,
        "remove",
        () => act(() => editor.remove()),
        editor.selection !== null,
      ),
      h("span", { class: "hint" }, tool === null ? say("hintEdit") : say("hintPlace")),
      helpButton("ladder"),
    );
  }

  function marks(network: number, errors: ProjectError[], boxes: string[]): Marks {
    const { selection, project } = editor;
    const mine = selection?.network === network ? selection : null;
    // Each error is shown on the innermost box that holds it.
    const wrong = new Set(
      errors
        .filter((e) => e.program === project.programs[editor.program]!.name)
        .filter((e) => e.network === network)
        .map((e) => innermost(boxes, e.at)),
    );
    const pick = (path: Path, range: boolean) => {
      rung = null;
      editor.select(network, path, range);
    };
    return {
      selected(path: Path) {
        if (mine === null) return false;
        const first = mine.path[mine.path.length - 1];
        if (mine.to === undefined || typeof first !== "number") {
          return within(pathText(path), pathText(mine.path));
        }
        const held = mine.path.slice(0, -1);
        for (let i = first; i <= mine.to; i++) {
          if (within(pathText(path), pathText([...held, i]))) return true;
        }
        return false;
      },
      wrong: (path) => wrong.has(pathText(path)),
      address: (operand) =>
        project.variables.find((v) => v.name.toLowerCase() === operand.toLowerCase())?.address ??
        "",
      pick,
      open(path) {
        pick(path, false);
        open();
      },
    };
  }

  function section(say: Words, errors: ProjectError[]): Child[] {
    const list = networksOf(editor.project.programs[editor.program]!);
    const rungs = list.map((network, i) => {
      // The coils stand at the right of the page.
      const drawing = layout(network, Math.max(kMinWidth, drawnRoom - kBesideRung));
      const boxes = drawing.boxes.map((box) => pathText(box.path));
      const used = tool !== null && !isChartTool(tool) ? tool : null;
      const offer: Offer | null =
        used === null
          ? null
          : {
              zones: zonesOf(drawing, isOutputTool(used)),
              label: (zone) => `${say(toolText(used))}: ${pathText(zone.path)} ${zone.place}`,
              press: (zone) => put(i, zone),
              start: (zone) => (dragged = { network: i, path: zone.path }),
              end(zone) {
                const from = dragged;
                dragged = null;
                // Released elsewhere: a branch around what lies between.
                if (from?.network !== i || zone.place !== "parallel") return;
                if (pathText(from.path) !== pathText(zone.path)) put(i, zone, from.path);
              },
            };
      const picked = rung === i;
      const spot = editor.selection;
      const box =
        editing !== null && spot?.network === i
          ? drawing.boxes.find((b) => pathText(b.path) === pathText(spot.path))
          : undefined;
      return h(
        "article",
        { class: picked ? "rung picked" : "rung", "data-network": i },
        h(
          "div",
          { class: "rail" },
          h(
            "button",
            {
              type: "button",
              "data-action": "rung",
              "aria-label": say("network", { number: i + 1 }),
              "aria-pressed": picked ? "true" : "false",
              onclick: () => {
                rung = picked ? null : i;
                editor.deselect();
              },
            },
            String(i + 1),
          ),
          ...(picked
            ? [
                iconButton(
                  "up",
                  say("moveUp"),
                  "network-up",
                  () => {
                    rung = i - 1;
                    editor.moveNetwork(i, -1);
                  },
                  i > 0,
                ),
                iconButton(
                  "down",
                  say("moveDown"),
                  "network-down",
                  () => {
                    rung = i + 1;
                    editor.moveNetwork(i, 1);
                  },
                  i < list.length - 1,
                ),
                iconButton("delete", say("removeNetwork"), "network-remove", () => {
                  rung = null;
                  editor.removeNetwork(i);
                }),
              ]
            : []),
        ),
        h(
          "div",
          { class: "body" },
          field(
            "comment",
            network.comment ?? "",
            say("comment"),
            (comment) => editor.commentNetwork(i, comment),
            { placeholder: say("comment"), class: "comment", maxlength: "1000" },
          ),
          h(
            "div",
            { class: "sheet" },
            drawNetwork(drawing, marks(i, errors, boxes), offer),
            box === undefined
              ? null
              : popover(
                  say,
                  editor,
                  {
                    // A form by the right end stays in the page.
                    x: Math.max(
                      0,
                      Math.min(box.x + kMargin, drawing.width + 2 * kMargin - kForm),
                    ),
                    y: box.y + box.h + kMargin,
                    key: editing!,
                  },
                  () => shut(false),
                ),
          ),
        ),
      );
    });
    return [
      palette(say),
      h("div", { class: "rungs" }, ...rungs),
      h(
        "button",
        {
          type: "button",
          class: "more",
          "data-action": "add-network",
          onclick: () => {
            // At the end of the section.
            rung = null;
            editor.deselect();
            editor.addNetwork();
          },
        },
        icon("add"),
        say("addNetwork"),
      ),
    ];
  }

  // What may be typed as an operand.
  function names(): HTMLElement {
    const { project, context } = editor;
    const offered = project.variables.map((v) => v.name);
    for (let i = 0; i < context.board.inputs; i++) offered.push(`%I${i}`);
    for (let i = 0; i < context.board.outputs; i++) offered.push(`%Q${i}`);
    for (const name of editor.places().keys()) {
      if (/^X[0-9]+$/.test(name) && !offered.includes(name)) offered.push(name);
    }
    return h(
      "datalist",
      { id: "plc-names" },
      ...offered.map((name) => h("option", { value: name })),
    );
  }

  // Shows the place of an error.
  function show(error: ProjectError): void {
    if (error.box !== undefined) {
      const index = editor.project.boxes?.findIndex((box) => box.name === error.box) ?? -1;
      if (index < 0) return;
      openBox(index);
      draw();
      const area = element.querySelector<HTMLTextAreaElement>("textarea.code");
      if (area !== null && error.line !== undefined) {
        const at = offsetOf(area.value, error.line, error.column!);
        area.focus();
        area.setSelectionRange(at, at);
      }
      return;
    }
    const program = editor.project.programs.findIndex((p) => p.name === error.program);
    if (editor.project.programs[program]?.language === "grafcet") {
      page = "program";
      editor.selectProgram(program);
      // The innermost part or action on the way to the error.
      const steps = error.at.match(/[A-Za-z_]+|[0-9]+/g) ?? [];
      const way = steps.map((step) => (/^[0-9]/.test(step) ? Number(step) : step));
      for (let length = way.length; length > 1; length--) {
        editor.pickPart(way.slice(0, length));
        if (editor.part !== null) return;
      }
      return draw();
    }
    if (program < 0 || error.network === undefined) {
      // An error of no network is one of the variables.
      page = "variables";
      draw();
      return;
    }
    page = "program";
    rung = null;
    editor.selectProgram(program);
    const network = networksOf(editor.project.programs[program]!)[error.network]!;
    const drawing = layout(network);
    const boxes = drawing.boxes.map((box) => pathText(box.path));
    const found = innermost(boxes, error.at);
    const box = drawing.boxes.find((b) => pathText(b.path) === found);
    if (box !== undefined) editor.select(error.network, box.path);
    else draw();
  }

  function errorList(say: Words, errors: ProjectError[]): HTMLElement {
    const where = (error: ProjectError) => {
      if (error.box !== undefined) {
        const { box: name, line } = error;
        return line === undefined ? name : say("boxPlace", { name, line });
      }
      if (error.program === undefined) return say("variables");
      const program = editor.project.programs.find((p) => p.name === error.program);
      return program?.language === "grafcet"
        ? `${error.program}, ${chartPlace(say, program.chart, error.at)}`
        : `${error.program}, ${say("network", { number: (error.network ?? 0) + 1 })}`;
    };
    return h(
      "section",
      { class: "errors", hidden: errors.length === 0 },
      h(
        "ul",
        {},
        ...errors.map((error) =>
          h(
            "li",
            {},
            h(
              "button",
              { type: "button", onclick: () => show(error) },
              `${where(error)} : ${errorText(language, error.code)}` +
                (error.detail ? ` (${error.detail})` : ""),
            ),
          ),
        ),
      ),
      helpButton("errors"),
    );
  }

  function whole(say: Words): HTMLElement {
    const errors = editor.errors();
    const charted = editor.project.programs[editor.program]!.language === "grafcet";
    const main: Child[] =
      page === "program"
        ? (charted ? chart : section)(say, errors)
        : page === "variables"
          ? [variables(say, editor)]
          : page === "box"
            ? [
                boxPage(say, editor, {
                  language,
                  index: boxShown,
                  bench,
                  removed: () => {
                    page = "program";
                    dropBench();
                    draw();
                  },
                  ...benchActions,
                }),
              ]
            : [];
    return h(
      "div",
      {},
      h(
        "div",
        { class: "head-bars" },
        top(say, errors),
        confirmation(say),
        // The program is loaded before the panel tells about it.
        simulating
          ? (simulation.load(editor.binary()),
            simulationPanel(say, editor, simulation, panelActions))
          : null,
      ),
      tree(say, errors),
      h(
        "main",
        {
          class: "work",
          "data-key": page === "program" && charted ? "chart" : page,
          hidden: page === "board",
        },
        ...main,
      ),
      errorList(say, errors),
      names(),
    );
  }

  // Heard on the whole page: the element that had the focus may be gone after a change.
  const keys = (event: KeyboardEvent) => {
    // A view that is not on screen hears nothing, nor one under a window of help.
    if (!element.isConnected || document.querySelector("dialog[open]") !== null) return;
    if (event.key === "Escape") {
      if (editing !== null) shut(true);
      else if (tool !== null) take(null);
      else editor.deselect();
      event.preventDefault();
      return;
    }
    // In a field, the keys edit its text.
    if ((event.target as Element).matches("input, select, textarea")) return;
    const letter = event.key.toLowerCase();
    // On the page of the board, nothing of the program shows.
    if (page === "board") return;
    if (event.ctrlKey || event.metaKey) {
      if (letter === "z" && !event.shiftKey) act(() => editor.undo());
      else if (letter === "y" || letter === "z") act(() => editor.redo());
      else return;
    } else if (page !== "program" || event.altKey || event.repeat) {
      return;
    } else if (event.key === "Delete") {
      act(() => editor.remove());
    } else {
      const charted = editor.project.programs[editor.program]!.language === "grafcet";
      const found = charted
        ? Object.entries(kChartKeys).find(([, [, key]]) => key === letter)?.[0]
        : kTools.find((entry) => entry?.[2] === letter)?.[0];
      if (found === undefined) return;
      take(found as Tool | ChartTool);
    }
    event.preventDefault();
  };
  // A drag released away from every place is given up.
  const release = () => queueMicrotask(() => (dragged = null));
  document.addEventListener("keydown", keys);
  document.addEventListener("pointerup", release);
  document.addEventListener("visibilitychange", follow);

  return {
    element,
    draw(wanted) {
      language = wanted;
      draw();
    },
    leave() {
      halt();
      editing = null;
      tool = null;
      live.watch([]);
      online.cancel();
    },
    show(card, status) {
      if (boardPlace.firstChild !== card) boardPlace.replaceChildren(card, extra.element);
      if (page === "board") extra.shown();
      online.see(status);
      const now = JSON.stringify([online.status?.state, online.status?.program]);
      if (seen === now) return follow();
      seen = now;
      draw();
    },
    close() {
      halt();
      resized.disconnect();
      document.removeEventListener("keydown", keys);
      document.removeEventListener("pointerup", release);
      document.removeEventListener("visibilitychange", follow);
      live.watch([]);
    },
  };
}

const toolText = (tool: Tool): TextKey => kTools.find((entry) => entry?.[0] === tool)![1];
