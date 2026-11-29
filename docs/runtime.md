# Runtime: start-up, tasks and restarts

What the firmware does on a board. The logic is in `firmware/lib/core/` and
`firmware/lib/services/` and is tested on a PC with simulated hardware. The chip code is in
`firmware/lib/esp32/`.

On an ESP32-S3-DevKitC-1, with nothing wired: start-up, run and
stop, automatic start after the reset button, live values and the reset by BOOT button
have been seen to work. With a small program and 150 status requests, a cycle every
10 ms lasted 0.4 ms at most and started 0.03 ms late at most. Flash writes, made out of
run, delayed a cycle by up to 0.2 s. One start with automatic run showed 0.4 ms of
jitter while the radio started.

## Start-up

1. The outputs go to their rest values (see [board drivers](board-drivers.md)). Then the
   random generator is seeded, before the radio and the analog inputs are used.
2. The flash storage is mounted. A partition that cannot be mounted is **formatted**: a
   new board, or lost content. The console says so.
3. The password file and the stored program are read and checked. Without a usable
   program, the controller waits in STOP.
4. The component tasks start, then the scan task, then the supervisor.
5. The network settings are read, the interfaces start, then the web server and the web
   task.

**Automatic start** is off on a new board. With it, set through the
[API](api.md#routes), the stored program runs as soon as the board starts, after a power
cut too, even if it had been stopped before. It applies only to a board that has a
password: without one nobody could stop the program. After a crash or a watchdog restart
the controller still waits in FAULT. A demonstration build starts its program in the same
conditions.

## Tasks

| Task | Core | Priority | Role |
|---|---|---|---|
| scan | 1 | highest of the firmware | one cycle every 10 ms |
| supervisor | 0 | just below | if no cycle ends for 1 s: tries to put the outputs at rest, then restarts the board |
| service, one per group | 0 | low | calls the components |
| web | 0 | lowest | button, sessions, links, interfaces, live values, console report |
| web server | 0 | lowest | answers the requests; hashes passwords |
| loop | 1 | lowest | holds the outputs at rest if the scan task could not start; says so if the web task is stuck |

Critical components and slow ones (calls above 20 ms) have a task of their own; the
others share one. The cycle waits for a sign of life of a component for two of its
periods, the longest calls of every component of its task, and one second.

**A restart does not reset the pins nor the chips around them.** After a crash or a
watchdog restart, outputs keep what they drove until the firmware puts them at rest, the
first thing in `setup()`. Only the supervisor can do it before restarting. The time in
between has not been measured. Flash writes are left to the task watchdog: the
supervisor does not count them.

A late cycle is not caught up: the period starts again. A task watchdog watches the scan
and the service tasks (5 s, longer if components may take longer).

On a chip with one core, every task would run on it; only the two-core ESP32-S3 is built.

## Work handed to the scan task

Only the scan task writes to flash. Another task hands it a write, or a new program,
through a mailbox (`plc/scan_mailbox.h`): one job at a time, done between two cycles.

- During a run, a write and a new program are refused at once.
- The caller gives up if the scan has not taken the job in time; a job taken is finished.
- A new program is loaded, then saved. If it cannot be saved, the program in flash is
  loaded again; without one, the new program stays in memory until a restart.
- The wait of the caller is 1 s on top of two scan periods.

The logic is tested on a PC.

## Variables shared with a network service

A variable of a program is hidden from the network unless its
[`access`](project-format.md#variables) says otherwise. For those that are open, the
scan task serves a network service without lock nor wait (`plc/exchange.h`):

- every 50 ms, and at once when the program or the run state changes or a write has
  been taken, it copies their values after a cycle;
- it gives their names and types when asked: at once for a new program, else once every
  50 ms at most;
- it applies what the service wants written **between two cycles**, before the next one:
  32 writes can wait, a write beyond that is refused at once. The next values tell for
  each write whether it was applied or refused.

A write is applied only **during a run**, to a variable open to writing, for the program
it was meant for, with a value that fits the type (a REAL must be a finite number). Any
other one changes nothing: out of run it would be erased by the next start anyway. A
write that still waited when the service was turned off is refused too.

**A written value is used like any other.** A write into an output of the board drives
it, until the program writes over it. A variable that bounds a loop or divides can stop
the board in fault if the network gives it a bad value: open to writing only what may be
any value of its type. Texts are not shared. The service is off unless turned on, and
then costs the cycle nothing.

**No network service uses this yet**: it is the ground of the OPC UA server. Tested on a
PC. Its cost comes after the scan and is **not counted** in the scan time nor in the
worst case; it has not been measured on a board.

## Restarts and faults

| Cause | At the next start |
|---|---|
| power on, brownout | the program starts as configured; the crash count restarts |
| restart asked by the firmware | the same, the count is kept |
| crash | FAULT `crash restart`, until acknowledged |
| watchdog, or restart by the supervisor | FAULT `watchdog reset`, until acknowledged |

The cause given by the reset button depends on the chip and has not been checked: it may
count as a power on.

Three crashes or watchdog restarts in a row: the **previous program** replaces the one in
use. Three more, or no previous program: no program is used. The count restarts after one
minute without restart. It is kept in a RAM area that a restart does not clear.

## Program slots

The flash holds two programs: the one in use and the one before it. A new program is
written to the free slot and read back before a small record, replaced as a whole, makes
it the one in use. A program that the controller refuses at start-up is replaced by the
previous one.

## Retained variables

A program declares how many of its first memory bits and first data cells are retained
(see [the program format](program-format.md)).

| Event | Retained values |
|---|---|
| stop then run, crash, watchdog, restart | those of the last complete cycle |
| **power loss** | those saved when a run last **ended** (stop or fault) |
| another program | initial values; those of the program before are lost |

Flash is never written during a run: a write stalls the processor. After each run of the
program the values are copied, with a check, to a RAM area that a restart does not
clear. When a run ends they are written to flash, between two cycles; the cycle waits.
Values that a restart kept are also written at the next start. A failed write is tried
again every 5 s, out of run, and counted.

**A power cut during a run therefore brings back the values of the last stop.** A program
that runs for months without a stop would come back with values that old.

## Not measured, not covered

- Scan time, jitter, duration of a flash write and cost of the retained copy have not
  been measured on a board. The worst case checked at load counts an estimate of that
  copy.
- A built-in program is not used when the storage cannot be mounted or the choice of
  programs cannot be read.
- The table of instruction costs used to refuse slow programs holds estimates.
- A flash write also stalls the component tasks: a component call in progress may then
  exceed its time limit and be prepared again.
- A demonstration program (first output follows first input) is built in only with
  `-DPLC_DEMO_PROGRAM`, and then starts by itself on a board with a password.
