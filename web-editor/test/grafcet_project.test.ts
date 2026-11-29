// The check of the GRAFCET programs of a project.
import assert from "node:assert/strict";
import { describe, test } from "node:test";

import { checkProject, checkShape } from "../src/model/project_check.ts";
import type { Part, Project } from "../src/model/project.ts";
import {
  bit,
  choice,
  during,
  first,
  grafcet,
  input,
  jump,
  onEntry,
  onExit,
  output,
  projectOf,
  step,
  together,
  when,
} from "./charts.ts";

const variables = [
  input("a", 0),
  input("b", 1),
  output("motor", 0),
  output("lamp", 1),
  bit("memory"),
  { name: "count", type: "DINT" as const },
];

const of = (...chart: Part[]) => projectOf(variables, grafcet("Cycle", ...chart));

const codes = (source: unknown) => checkProject(source).errors.map((error) => error.code);

function accepted(source: Project): void {
  assert.deepEqual(checkProject(source).errors, []);
}

// at: the place of the only error.
function refused(code: string, source: unknown, at?: string): void {
  const { errors, project } = checkProject(source);
  assert.deepEqual(
    errors.map((error) => error.code),
    [code],
    JSON.stringify(errors),
  );
  assert.equal(project, null);
  if (at !== undefined) assert.equal(errors[0]!.at, at);
}

describe("a GRAFCET program", () => {
  test("holds steps, transitions and their actions", () => {
    accepted(of());
    accepted(of(first(0)));
    accepted(
      of(
        first(0, during("motor"), during("lamp", "2s/X0 AND NOT b"), onEntry("set", "memory")),
        when("a"),
        step(1, onExit("reset", "memory")),
        when("RE(b) OR count > 3"),
        jump(0),
      ),
    );
    accepted(of(first(0), when("1"), step(1)));
  });

  test("holds a choice between sequences", () => {
    accepted(
      of(
        first(0),
        choice([when("a"), step(1), when("b")], [when("b"), step(2), when("a")]),
        step(3),
        when("a"),
        jump(0),
      ),
    );
    // Branches that all go elsewhere leave nothing after them.
    accepted(of(first(0), choice([when("a"), jump(0)], [when("b"), step(1), when("a"), jump(0)])));
    // A branch may skip, and a choice may hold another one.
    accepted(
      of(
        first(0),
        choice(
          [when("a")],
          [
            when("b"),
            step(1),
            choice([when("a")], [when("b"), jump(0)]),
            step(2),
            when("a"),
          ],
        ),
        step(3),
      ),
    );
  });

  test("holds sequences that run together", () => {
    accepted(
      of(
        first(0),
        when("a"),
        together(
          [step(1), when("b"), step(2)],
          [step(3), choice([when("a"), step(4), when("b")], [when("b"), jump(3)]), step(5)],
        ),
        when("1"),
        jump(0),
      ),
    );
  });

  test("wants steps and transitions to alternate", () => {
    refused("badSequence", of(when("a"), first(0)), "chart[0]");
    refused("badSequence", of(first(0), step(1)), "chart[1]");
    refused("badSequence", of(first(0), when("a"), when("b"), step(1)), "chart[2]");
    refused("badSequence", of(first(0), when("a")), "chart[1]");
    refused("badSequence", of(first(0), jump(0)), "chart[1]");
    refused("badSequence", of(first(0), when("a"), jump(0), step(1)), "chart[3]");
  });

  test("wants branches that begin and end as their kind asks", () => {
    const after = [step(9)];
    refused(
      "badSequence",
      of(first(0), choice([step(1), when("a")], [when("b")]), ...after),
      "chart[1].branches[0][0]",
    );
    refused(
      "badSequence",
      of(first(0), choice([when("a"), step(1)], [when("b")]), ...after),
      "chart[1].branches[0][1]",
    );
    refused("badSequence", of(first(0), choice([when("a")], []), ...after), "chart[1].branches[1]");
    // A choice that leaves a branch open needs the step where it ends.
    refused(
      "badSequence",
      of(first(0), choice([when("a")], [when("b"), jump(0)])),
      "chart[1]",
    );
    refused(
      "badSequence",
      of(first(0), choice([when("a"), jump(0)], [when("b"), jump(0)]), step(1)),
      "chart[2]",
    );
    refused(
      "badSequence",
      of(first(0), choice([when("a")], [when("b")]), when("a"), step(1)),
      "chart[2]",
    );
    const parallel = together([step(1)], [step(2)]);
    refused("badSequence", of(first(0), parallel, when("a"), step(9)), "chart[1]");
    refused("badSequence", of(first(0), when("a"), parallel), "chart[2]");
    refused("badSequence", of(first(0), when("a"), parallel, step(9)), "chart[3]");
    refused(
      "badSequence",
      of(first(0), when("a"), together([when("a"), step(1)], [step(2)]), when("b"), step(9)),
      "chart[2].branches[0][0]",
    );
    refused(
      "badSequence",
      of(first(0), when("a"), together([step(1), when("a")], [step(2)]), when("b"), step(9)),
      "chart[2].branches[0][1]",
    );
    // A sequence that runs together with others cannot leave for good.
    refused(
      "badSequence",
      of(
        first(0),
        when("a"),
        together(
          [step(1), choice([when("a"), jump(1)], [when("b"), jump(1)])],
          [step(2)],
        ),
        when("b"),
        step(9),
      ),
      "chart[2].branches[0][1]",
    );
  });

  test("wants two branches at least", () => {
    refused("badShape", of(first(0), choice([when("a")]), step(1)), "chart[1].branches");
  });

  test("keeps a jump among the sequences it belongs to", () => {
    refused("unknownStep", of(first(0), when("a"), jump(7)), "chart[2].step");
    // Out of the branches that run together, into them, and across them.
    refused(
      "badJump",
      of(
        first(0),
        when("a"),
        together([step(1), choice([when("a")], [when("b"), jump(0)]), step(2)], [step(3)]),
        when("b"),
        jump(0),
      ),
      "chart[2].branches[0][1].branches[1][1].step",
    );
    refused(
      "badJump",
      of(first(0), when("a"), together([step(1)], [step(2)]), when("b"), jump(1)),
      "chart[4].step",
    );
    refused(
      "badJump",
      of(
        first(0),
        when("a"),
        together([step(1), choice([when("a")], [when("b"), jump(3)]), step(2)], [step(3)]),
        when("b"),
        jump(0),
      ),
    );
    // A jump stays in its program.
    refused(
      "unknownStep",
      projectOf(
        variables,
        grafcet("A", first(0)),
        grafcet("B", first(1), when("a"), jump(0)),
      ),
    );
  });

  test("wants an initial step", () => {
    refused("noInitialStep", of(step(0), when("a"), jump(0)), "chart");
  });

  test("has one initial step, outside the sequences that run together", () => {
    refused(
      "badInitialStep",
      of(first(0), when("a"), first(1), when("b"), jump(0)),
      "chart[2].initial",
    );
    refused(
      "badInitialStep",
      of(step(0), when("a"), together([first(1)], [step(2)]), when("b"), jump(0)),
      "chart[2].branches[0][0].initial",
    );
    // In a branch of a choice, and one for each chart.
    accepted(
      of(
        step(0),
        choice([when("a"), first(1), when("b")], [when("b")]),
        step(2),
        when("a"),
        jump(0),
      ),
    );
    accepted(projectOf(variables, grafcet("A", first(0)), grafcet("B", first(1))));
  });

  test("numbers each step once in the project", () => {
    refused("duplicateStep", of(first(0), when("a"), step(0)), "chart[2].number");
    refused(
      "duplicateStep",
      projectOf(variables, grafcet("A", first(0)), grafcet("B", first(0))),
      "chart[0].number",
    );
    refused("badStep", of(first(-1)), "chart[0].number");
    refused("badStep", of(first(1000)));
    refused("badStep", of(first(1.5)));
    refused("badShape", of(first("1" as never)));
  });

  test("keeps the names of its steps for them", () => {
    refused(
      "duplicateName",
      projectOf([bit("x0")], grafcet("A", first(0))),
      "chart[0].number",
    );
    // A name that no step takes is free.
    accepted(projectOf([bit("x7")], grafcet("A", first(0))));
    refused(
      "duplicateName",
      projectOf(
        variables,
        grafcet("A", first(0)),
        {
          name: "B",
          language: "ladder",
          networks: [
            {
              logic: { kind: "block", type: "TON", name: "X0", pins: { PT: 1 } },
              outputs: [{ kind: "coil", target: "lamp" }],
            },
          ],
        },
      ),
    );
  });

  test("lets a ladder program read a step, not write it", () => {
    const ladder = (operand: string, target: string): Project =>
      projectOf(variables, grafcet("A", first(2)), {
        name: "B",
        language: "ladder",
        networks: [{ logic: { kind: "contact", operand }, outputs: [{ kind: "coil", target }] }],
      });
    accepted(ladder("X2", "lamp"));
    accepted(ladder("x2", "lamp"));
    refused("notWritable", ladder("a", "X2"));
    refused("unknownName", ladder("X3", "lamp"));
  });

  test("judges the names of its conditions", () => {
    const transition = (condition: string) => of(first(0), when(condition), step(1));
    const at = "chart[1].condition";
    refused("badCondition", transition(""), at);
    refused("badCondition", transition("a AND"), at);
    refused("unknownName", transition("missing"), at);
    refused("unknownName", transition("RE(missing)"), at);
    refused("unknownName", transition("missing > 1"), at);
    refused("unknownName", transition("T.Q"), at);
    refused("notBoolean", transition("count"), at);
    refused("notBoolean", transition("FE(count)"), at);
    refused("notBoolean", transition("%IW0"), at);
    refused("unknownStep", transition("1s/X5"), at);
    refused("unknownName", transition("X5"), at);
    accepted(transition("X1 OR %I3 OR 1s/X1 OR %IW0 > 5"));
    // A step of another program may be read.
    accepted(
      projectOf(
        variables,
        grafcet("A", first(0), when("X10 AND 1s/X10"), step(1)),
        grafcet("B", first(10)),
      ),
    );
    refused(
      "badCondition",
      of(first(0, during("motor", "a OR"))),
      "chart[0].actions[0].when",
    );
  });

  test("judges the targets of its actions", () => {
    const at = "chart[0].actions[0].target";
    refused("unknownName", of(first(0, during("missing"))), at);
    refused("badOperand", of(first(0, during(""))), at);
    refused("notWritable", of(first(0, during("a"))), at);
    refused("notWritable", of(first(0, onEntry("set", "X0"))), at);
    refused("notBoolean", of(first(0, during("count"))), at);
    // A target is either held by its steps or set and reset, not both.
    refused(
      "conflictingAction",
      of(first(0, during("motor")), when("a"), step(1, onEntry("reset", "MOTOR"))),
      "chart[2].actions[0].target",
    );
    refused(
      "conflictingAction",
      of(first(0, onExit("set", "motor"), during("motor"))),
      "chart[0].actions[1].target",
    );
    accepted(of(first(0, during("motor")), when("a"), step(1, during("motor"))));
    // The same point of the board under its address is the same target.
    refused("conflictingAction", of(first(0, during("motor"), onEntry("set", "%Q0"))));
    refused("conflictingAction", of(first(0, during("%Q1"), onExit("reset", "lamp"))));
    accepted(of(first(0, during("motor"), onEntry("set", "%Q1"))));
  });

  test("wants the keys of each part and no other", () => {
    const wrong = (part: unknown) => of(first(0), part as Part, step(1));
    refused("badElement", wrong({ kind: "loop" }), "chart[1]");
    refused("badShape", wrong(null), "chart[1]");
    refused("badShape", wrong({ kind: "transition" }), "chart[1].condition");
    refused("unknownKey", wrong({ kind: "transition", condition: "a", to: 1 }));
    const action = (value: unknown) => of(first(0, value as never));
    refused("badElement", action({ kind: "pulse", target: "motor" }));
    refused("badElement", action({ kind: "set", target: "motor" }), "chart[0].actions[0].on");
    refused("badElement", action({ kind: "set", target: "motor", on: "always" }));
    refused("unknownKey", action({ kind: "continuous", target: "motor", on: "activation" }));
    refused("unknownKey", action({ kind: "reset", target: "motor", on: "activation", when: "a" }));
    refused("badOperand", action({ kind: "continuous", target: 4 }));
    refused("badShape", action({ kind: "continuous", target: "motor", when: 1 }));
    refused("unknownKey", { ...of(), programs: [{ ...grafcet("A"), networks: [] }] });
    refused("badShape", { ...of(), programs: [{ name: "A", language: "grafcet" }] });
    refused("badLanguage", { ...of(), programs: [{ name: "A", language: "list" }] });
  });

  test("has its limits", () => {
    const long = "a".repeat(201);
    assert.ok(codes(of(first(0), when(long), step(1))).includes("tooMany"));
    const actions = Array.from({ length: 17 }, () => during("motor"));
    assert.ok(codes(of(first(0, ...actions))).includes("tooMany"));
    const branches = Array.from({ length: 17 }, () => [when("a")]);
    assert.ok(codes(of(first(0), choice(...branches), step(1))).includes("tooMany"));
    const many: Part[] = [first(0)];
    for (let i = 1; i <= 128; i++) many.push(when("a"), step(i));
    assert.deepEqual(codes(of(...many)), ["tooMany"]);
    accepted(of(...many.slice(0, -2)));
    let deep: Part = choice([when("a")], [when("b")]);
    for (let i = 1; i < 9; i++) {
      deep = choice([when("a"), step(100 + i), deep, step(110 + i), when("a")], [when("b")]);
    }
    assert.ok(codes(of(first(0), deep, step(1))).includes("tooDeep"));
  });

  test("never throws, whatever it holds", () => {
    const strange = [null, 1, "a", [], {}, [null], { kind: 1 }, { kind: "choice" }];
    for (const value of strange) {
      const chart = (held: unknown) => ({
        ...of(),
        programs: [{ name: "A", language: "grafcet", chart: held }],
      });
      for (const source of [
        chart(value),
        chart([value]),
        chart([{ kind: "choice", branches: value }]),
        chart([{ kind: "parallel", branches: [value, value] }]),
        chart([{ kind: "step", number: value, actions: value }]),
        chart([{ kind: "step", number: 0, actions: [value] }]),
        chart([{ kind: "jump", step: value }]),
      ]) {
        assert.doesNotThrow(() => checkProject(source), JSON.stringify(source));
        assert.doesNotThrow(() => checkShape(source));
      }
    }
  });
});

test("a chart being written keeps its form", () => {
  const unfinished = of(
    step(0, during(""), during("missing", "a AND")),
    step(0),
    when(""),
    jump(9),
    first(1),
    when("zz"),
  );
  assert.deepEqual(checkShape(unfinished), []);
  assert.ok(checkProject(unfinished).errors.length > 5);
  assert.notDeepEqual(checkShape(of(first(0), { kind: "jump", step: "0" } as never)), []);
});
