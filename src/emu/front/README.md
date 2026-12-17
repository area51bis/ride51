# emu/front — emulator front ends

Library `emufront`. C99 (D-017). Prefix (D-030): `emu_` / `Emu` / `EMU_`.

What the emulator programs (`ride-dos`, `ride-zx`, `ride-cpc`) share around their machines,
none of it knowing a machine: emulated time paced by the host's clock
(07 §3), the machine's sound to the host's audio device (02 §7), pictures
saved as PNG (headless screenshots, tests), the options every emulator
takes and exit statuses, serving the machine to the debugger (D-050).

| File | Contents |
|------|----------|
| `emu_front.h` | The API |
| `emu_pace.c` | Each turn runs the machine to where the host's clock says; after a pause of the host (over 100 ms behind) it goes on from now; unlimited, a frame a turn |
| `emu_audio.c` | The device's thread pulls the machine's sound ring and keeps it near a target fill by playing at most 0.5% faster or slower (linear interpolation); dry, the last frame is held; far too full, the excess is dropped |
| `emu_archive.c` | The files a program opens, also from ZIP archives (core/zip): a file's bytes or an archive's entry's, the entries it opens |
| `emu_disk.c` | A disk written to its file in the format of its extension; the disks' files (EmuDiskFiles: each drive's written back when changed, Save as) (with emu/disk: only the emulators with disks link it) |
| `emu_png.c` | 0xRRGGBB pixels as a PNG (core/png), written atomically |
| `emu_options.c` | The common options (`--headless`, `--debug-port`, `--screenshot`, ...) beside each program's own, from one table each; the program's settings (D-135: a choice's `--id VALUE`, a toggle's `--id`); a Z80 address (`--entry`) |
| `emu_shader.c` | A shader's parameters (D-135) as its file declares them (`#pragma parameter`, RetroArch's, a choice's names ours), a value fitted to its range and step |
| `emu_ui.c` | An emulator's description (D-135): `data/emulators/<program>.json` and `common.json` read, its settings (their values written or a list of the program's), its commands and menus kept for the window |
| `emu_debug.c` | Listening for the debugger (with --entry, the target run there first), one turn of serving it paced as the window runs; `emu_run`: an emulator run headless, in its window or in the IDE's screen, debugged or not |
| `emu_screen.c` | The IDE's screen (`--screen`, D-051's integrated mode): the shared memory opened as an `rdp_screen` writer, and the run that serves the debugger, draws each changed picture there and tells it (FRAME), and between frames waits for requests (`rdp_server_wait`) so keys are taken at once |

Limitations: without an audio library or device the program carries on
silent (the reason on stderr).
