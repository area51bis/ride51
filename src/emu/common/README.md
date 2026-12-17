# emu/common — emu-common

Library `emucommon` (D-011). C99 (D-017). Prefix (D-030): `emu_` / `Emu` / `EMU_`.

What every emulated machine shares (02 §2). Today: emulated time, the
event scheduler (07 §3, D-048 step 2) and sound (02 §7, D-049 step 3).

| File | Contents |
|------|----------|
| `emu_clock.h/.c` | `EmuTime` (ticks of the machine's master clock), clock domains as exact fractions of it, a 128-bit multiply-divide |
| `emu_sched.h/.c` | The event scheduler: devices register events once and schedule them at absolute times; the machine runs to the earliest |
| `emu_typing.h/.c` | Text typed into a machine as a person would: each character's keys held, then released, as events of its scheduler |
| `emu_beeper.h/.c` | A one-bit speaker: the mean level of each output frame from the changes the machine tells, as parts summed (a port, a tape) |
| `emu_watch.h/.c` | What a debugger watches (D-050), whatever the CPU: memory by the CPU's address or the RAM's byte wherever it is paged, ports, interrupts by their vectors; the CPU's pages (up to 4096: the 65816's 16 MB in 4 KB) and its stop given by the machine |
| `emu_stop.h` | Why a machine's run returned (`EmuStop`), the same for every machine |
| `emu_fm.h/.c` | The log-sine and exponential ROMs Yamaha's FM chips share (the YM2413's, the YM2612's) |
| `emu_rom.h/.c` | A ROM (a BIOS, the user's) checked by its SHA-1 against a list of the good dumps' |
| `emu_sound.h/.c` | A machine's sound in emulated time: sources add frames where they belong, the machine flushes them to a ring the host's audio thread reads |

Design notes:
- Conversions between domains are computed from absolute times, never
  accumulated, so nothing drifts however long a machine runs.
- The scheduler does not own the clock: the machine says what time it is
  (mid-run, the CPU's count) and is told when an event lands before the end
  of the current run, to cut it short.
- No allocation after initialization; a machine has a handful of events,
  so the earliest is found by a scan only when it changes.
