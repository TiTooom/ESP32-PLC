# tests

Tests run on the host, without a board.

## Board profiles

`profiles/` tests the profile check, the components of a profile, the generated C++
header and the environments of `platformio.ini` (Python 3.9 or later, standard library only). The header tests compile it
with `g++` and are reported as skipped without it. From the repository root:

```sh
python -m unittest discover -s tests/profiles
```

## Web page

`page/` tests the C++ header that holds the page of the web editor, and when its build is
refused (Python, standard library only; the compiled check needs `g++`):

```sh
python -m unittest discover -s tests/page
```

## Editor and firmware

Programs in `cross/` run parts of the firmware on the PC for the tests of
[the editor](../web-editor/), which build and call them:

- `engine_runner.cpp` runs a program binary on the engine, scan by scan: inputs given,
  values asked back; it also lists the standard blocks. Both sides of
  [the program format](../docs/program-format.md) are thus checked together.
- `api_runner.cpp` answers requests and live frames with the [web API](../docs/api.md),
  on a station with fake hardware whose inputs the tests set.

`pio test` ignores `page/` and `cross/`.

## Engine

Unity framework. One `test_*` folder per suite.

```sh
cd firmware
pio test -e native
pio test -e native -f test_program_fuzz -v   # one suite, with its output
```

| Suite | Checks |
|---|---|
| `test_smoke` | the toolchain |
| `test_driver_inputs` | input pins: pulls, inversion, filter, failures |
| `test_driver_tca9554` | expander: safe start, refresh, restarted or silent chip |
| `test_driver_board_io` | a whole board: rest at start, mapping of outputs, failures, with the controller |
| `test_net_connections` | share of the network connections between the web and the services |
| `test_net_settings` | network settings: factory values, check, file, damaged files |
| `test_net_driver` | interfaces following the plan and the settings, network of a connection |
| `test_web_station` | the web task: button, requests told apart by address, live values |
| `test_net_link` | choice of the links: first configuration, plant network, access point, Wi-Fi tries |
| `test_auth_account` | administrator password, its file, damaged files, reset by a held button |
| `test_auth_sessions` | login, sessions, limit of wrong passwords, change of password |
| `test_services_station` | station settings: automatic start, its file, damaged files |
| `test_services_requests` | work handed to the scan task: flash writes, program upload, reset |
| `test_api_json` | the JSON read and written by the web API, random texts |
| `test_api_routes` | every route on a whole station: access, bodies, answers, random requests |
| `test_api_live` | live values: addresses, frames, rate, two threads |
| `test_controller_platform` | faults reported from outside, status for other tasks, retained values, end of cycle |
| `test_component_groups` | components shared between tasks, long safe states, command timeouts |
| `test_services_store` | program slots, power cuts, crash count, stall detector |
| `test_services_runner` | a whole station across restarts and power cycles, retained values |
| `test_services_exchange` | variables shared with a network service: reading, writing between cycles, refusals, two threads |
| `test_component_text` | STRING pins: bindings in a program, texts to and from a component |
| `test_component_examples` | the component template and the SHT3x sensor with fake hardware |
| `test_crc32` | CRC-32 values and chaining |
| `test_block_registry` | registration limits |
| `test_program_header` | header, CRC, sizes, truncation, count limits |
| `test_program_sections` | blocks, components, strings, data, symbols |
| `test_program_code` | instructions, operands, jumps, reachability, stack depth |
| `test_program_access` | reading a loaded program, symbol order, changed buffers |
| `test_program_timing` | worst-case cycles of a program |
| `test_memory` | `Memory::reset` |
| `test_vm_integer` | data movement, logic, integers, jumps |
| `test_vm_real` | REAL operations and conversions |
| `test_vm_blocks_strings` | block pins and calls, strings |
| `test_vm_faults` | execution faults, binaries corrupted after loading |
| `test_program_fuzz` | random and mutated programs, random names |
| `test_standard_registry` | standard block registration, descriptors, costs, memory use |
| `test_block_timers` | TON, TOF, TP timing diagrams, limits, counter wrap |
| `test_block_counters` | CTU, CTD, priorities, DINT limits |
| `test_block_edges` | R_TRIG, F_TRIG, SR, RS |
| `test_block_random` | standard blocks against reference models |
| `test_controller_states` | states, requests, automatic start |
| `test_controller_load` | accepted, refused and busy loads, requests and memory, caller's buffer |
| `test_controller_budget` | refusal of programs too slow for the period |
| `test_controller_scan` | one cycle: inputs, outputs, watchdog, time |
| `test_controller_overrun` | scan time, overruns, values written, statistics |
| `test_controller_interval` | time between two cycles |
| `test_controller_faults` | I/O failures, execution faults, acknowledge |
| `test_controller_history` | fault numbers, which fault is acknowledged, I/O totals |
| `test_controller_threads` | requests from other threads |
| `test_controller_random` | random sequences against a model, mutated programs |
| `test_triple_buffer` | latest complete value, also between two threads |
| `test_component_add` | names, capacity and descriptor limits of components, late additions |
| `test_component_resolver` | pins seen by a program, binding of the instances |
| `test_component_service` | preparation, retries, periods, failures, rest after a failed begin, call time (declared or default), clock wraps |
| `test_component_stop` | start of the board, stop, safe state, components not in the program, rest first when all are served |
| `test_component_watch` | command timeout when the cycle falls silent, what the cycle then sees |
| `test_component_silence` | a service which falls silent, as the cycle and the controller see it |
| `test_component_command` | commands and the races between the cycle and the service |
| `test_component_link` | controller and components, automatic start, stalled cycle, critical components, loads |
| `test_component_threads` | cycle and service on two threads, invariants |
| `test_component_random` | random sequences against a model of the components |

Shared helpers are in `common/`. The program builder there follows
[the program format](../docs/program-format.md) without using engine code.
`fake_ports.h` replaces the clock, the I/O driver (failures and durations on demand) and
the watchdog. `sim_component.h` is a component driven by the test (results, call
durations, log of the calls), `component_fixture.h` drives a component host cycle by cycle
and `component_plant.h` links it to a controller.

Binaries are read from a buffer that ends before an inaccessible memory page, so reading
past the end stops the test. Random tests print their seed; set `PLC_TEST_SEED` to try
another one. After a crash, run with `-v` to see which random case caused it.
