# emu/cpc — the Amstrad CPC machine

Library `cpccore` (D-011, D-083: linked only into `cpc51` and the tests). C99 (D-017). Prefix (D-030): `cpc_` / `Cpc` / `CPC_`.

A CPC 464 or 6128 (15), on the shared chips of `emuchips` (the Z80, the AY).

| File | Contents |
|------|----------|
| `cpc_model.h/.c` | Models as data (464, 6128): RAM banks, ROM files, the CRTC type by default, devices |
| `cpc_machine.h/.c` | The machine: memory map (ROMs over RAM, the 6128's PAL), the 6128's µPD765A and drives (FA7Eh-FB7Fh), the tape deck (PLAY and the motor), ports as a table of devices by address lines, the Gate Array's wait states, the video a character at a time, the interrupt, the run against the scheduler, keys, typing |
| `cpc_crtc.h/.c` | The 6845: counters, sync and display, the five types' differences as data |
| `cpc_ga.h/.c` | The Gate Array: pens and inks, the mode taken at HSYNC, ROM enabling, the interrupt counter, a byte's pixels in each mode, the 27 colours (and the green monitor's) |
| `cpc_monitor.h/.c` | The monitor: lines from HSYNC, fields from VSYNC, free-running without them; the picture being drawn and the last complete |
| `cpc_ppi.h/.c` | The 8255 in mode 0: directions, latches, port C's bit set/reset |
| `cpc_keys.h/.c` | The 80 keys and the joystick: matrix positions, names, the keys of each character |
| `cpc_program.h/.c` | The binary program RUN" would load, read from its tape's records (CRCs checked), for a front end that starts it at once (`cpc_machine_start_tape_program`) |
| `cpc_snapshot.h/.c` | SNA snapshots, versions 1-3 (Caprice32's header): the model a file is of, load, save as version 3 |
| `cpc_text.h/.c` | The screen read back as text against the ROM's font, in any mode |

Design notes:
- The CPU reaches the bus once a microsecond: every page is hooked and
  each memory and I/O cycle waits until its /WAIT sample falls on the
  Gate Array's phase (15 §3); instruction lengths are not a table.
- The video runs a character at a time, brought up to the CPU before a
  write, an I/O cycle and an interrupt acknowledge, and at the end of the
  next HSYNC (the run's limit), where the interrupt counter steps; so
  nothing is drawn twice and /INT is seen after the instruction during
  which it rose.
- Writes to the CRTC or the Gate Array take effect at the microsecond
  they happen (mid-line inks, mode at the next HSYNC, CRTC registers).

Limitations (15 §9's later steps):
- No debugger yet.
- SSM codes (cpc_machine_set_ssm) are looked for only while a front end
  asks (cpc51's CSL scripts).
- Disk: the µPD765A's own limits (emu/disk's README); the drives are 3" ones
  (one head, 42 cylinders: the 6128's and an FD-1 as B), or a 3.5" one
  (two heads, 83 cylinders) for a disk only it can read (more than 42
  tracks, or two sides); DSK images only.
- Tape: played only (SAVE writes nothing); its signal is not heard
  through the speaker; it turns while PLAY is down and the motor runs,
  with no fast load through the firmware (the window runs at full speed
  while it turns); a front end may start a tape's first binary file at
  once instead (`cpc_machine_start_tape_program`), the files a program
  loads after it turning at the tape's speed. The
  PPI's pins read 1 while they are inputs, so the motor runs for the
  microseconds after power on before the firmware sets the PPI.
- Snapshots: version 3's chunks after the RAM are not read, and one whose
  RAM is only in them (size 0) is refused; the AY's envelope position
  and the CRTC's latched row address are not kept (the envelope starts
  again; the row address follows from the counters).
- The CRTC types differ only in their sync widths, readable registers and
  type 1's status; how each takes registers written mid-frame (ruptures),
  R8's skew and interlace, and their other quirks come with the
  real-machine tests (15 §7).
- The Gate Array's syncs to the monitor are modelled simply (HSYNC 2 µs
  late, at most 4 µs; VSYNC as the CRTC's); the interrupt acknowledge's
  wait phase and the exact µs at which a write is seen by the video are
  to be checked against test programs.
