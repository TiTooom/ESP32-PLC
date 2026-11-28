// Projects shared by the tests.

// A self-hold started by one button and stopped by another, and a lamp that lights two
// seconds after the motor starts.
export function selfHold() {
  return {
    format: 1,
    name: "Self hold",
    board: "esp32_s3_devkitc_1_n16r8",
    variables: [
      { name: "Start", type: "BOOL", address: "%I0" },
      { name: "Stop", type: "BOOL", address: "%I1" },
      { name: "Motor", type: "BOOL", address: "%Q0" },
      { name: "Lamp", type: "BOOL", address: "%Q1" },
      { name: "Delay", type: "TIME", initial: 2000 },
      { name: "Elapsed", type: "TIME" },
    ],
    programs: [
      {
        name: "Main",
        language: "ladder",
        networks: [
          {
            comment: "Motor",
            logic: {
              kind: "series",
              items: [
                {
                  kind: "parallel",
                  branches: [
                    { kind: "contact", operand: "Start" },
                    { kind: "contact", operand: "Motor" },
                  ],
                },
                { kind: "contact", operand: "Stop", negated: true },
              ],
            },
            outputs: [{ kind: "coil", target: "Motor" }],
          },
          {
            logic: {
              kind: "series",
              items: [
                { kind: "contact", operand: "Motor" },
                {
                  kind: "block",
                  type: "TON",
                  name: "LampDelay",
                  pins: { PT: "Delay", ET: "Elapsed" },
                },
              ],
            },
            outputs: [{ kind: "coil", target: "Lamp" }],
          },
        ],
      },
    ],
  };
}

export type Example = ReturnType<typeof selfHold>;
