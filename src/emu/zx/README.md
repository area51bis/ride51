# emu/zx — the ZX Spectrum machine

Part of `zxcore` (D-011, D-050: linked only into `zx51` and the tests). C99 (D-017). Prefix (D-030): `zx_` / `Zx` / `ZX_`.

A Spectrum 48K or 128K, a Pentagon 128 or an Inves Spectrum+, built on the Z80 core of `emu/z80` (06, D-052 step 2, D-060).

| File | Contents |
|------|----------|
| `zx_model.h/.c` | Models as data (48K, 128K, Pentagon 128, Inves Spectrum+): clock, frame geometry, where the ULA reads the screen (contention, floating bus), interrupt length, ROMs (the sets of ROMs it runs, D-070: files and what loads a tape) and RAM banks (contended ones, where they are after a reset, the screen's), devices, the ROM's tape loader |
| `zx_machine.h/.c` | The machine: memory map by banks (port 7FFDh's paging), bus callbacks (memory and I/O contention), ports as a table of devices by address lines, the frame loop against the scheduler, keys, Kempston |
| `zx_ula.h/.c` | The ULA: lazy video in 8-pixel blocks, border, FLASH, the shadow screen, the contention table, the floating bus, early or late timings, port FEh |
| `zx_ay.h/.c` | The AY-3-8912 (128K; the Pentagon's Turbo Sound has two, sharing the output): tones, noise, envelope, mixer, logarithmic volumes, rendered lazily and averaged per output frame; mono or ABC/ACB |
| `zx_serial.h/.c` | The 128K's RS232/MIDI socket on the AY's port A and a serial device on it: the Spectrum's bytes read as a UART does (each bit at its middle), bytes sent while its CTS says ready, DTR ready; lazy, nothing per T-state |
| `zx_beta.h/.c` | The Beta 128 disk interface (the Pentagon's): the WD1793's registers at 1Fh-7Fh and the system register at FFh (drive, master reset, HLT, side, density), answering only while TR-DOS's ROM is paged in |
| `zx_wd1793.h/.c` | The WD1793 and four drives, lazy: its state a function of time brought up to each access; every command (type I with step rates and verify, read/write sector, read address, read/write track, force interrupt), the disk's bytes met at 300 rpm (LOST DATA, RECORD NOT FOUND after 5 index pulses), the head unloading after 15, the master reset |
| `zx_disk.h/.c` | A floppy disk as each track's MFM bytes (6250, the clockless A1/C2 marked): tracks formatted from their sectors (deleted marks, CRC errors, IDs without data; gap 3 shortened to fit) and scanned back as the WD1793 finds them |
| `zx_disk_image.h/.c` | Image files as disks, by extension (a table): TRD (TR-DOS's layout, sectors 1, 9, 2, 10...) and SCL (through a TRD) here; `zx_disk_fdi.c`, `zx_disk_udi.c` (the disk byte for byte, CRC-32 checked), `zx_disk_td0.c` (Teledisk, its LZHUF decompression; saved uncompressed) |
| `zx_beeper.h/.c` | The beeper: EAR and MIC levels integrated per output frame in emulated time |
| `zx_keys.h/.c` | The 40 keys: matrix positions and names |
| `zx_snapshot.h/.c` | Snapshots of the models: SNA (its bytes from `zxformat`; the 128K's TR-DOS byte), Z80 (versions 1-3) and SZX (with the Beta's B128) load and save, the model a file is of, Z80's compression |
| `zx_tape.h/.c` | Tapes: TAP and TZX indexed and played as edges computed on demand; the standard block for the ROM's fast load; blocks described (TZX's names) and sought, for a tape browser |
| `zx_debug.h/.c` | The debug target (D-050): Z80 registers and the frame's T-state, memory, ports read without effects; on the 128K port 7FFDh as a register, every bank (space `bank`, translated to and from the CPU's view) and the AY's registers (space `ay`); disassembly from the instruction set's data (`z80isa`), breakpoints, the goals of `rdp_goals` |
| `zx_text.h/.c` | The screen shown read back as text against the character set CHARS points to (the 48K BASIC ROM's when it points into a ROM) |

Design notes:
- Nothing runs per T-state: contention is a table lookup per access to a
  contended page (the CPU core calls the machine only for hooked pages),
  the picture is drawn up to the current T-state only before a write to
  the screen or a border change, and the beeper integrates between its
  changes; the AY renders only before a register write and at a flush,
  and nothing at all while the sound is off.
- Models are descriptors (06 §1): the 48K, the 128K and the Pentagon 128
  are three entries; the 48K's RAM is banks 0-2 (at 4000h-FFFFh), the
  128K's and the Pentagon's 0-7 (the Pentagon: nothing contended, no
  floating bus, no snow, no late timings: devices and data, no branch). A CPU page
  is hooked when its bank is contended or is the one shown, so paging
  moves the hooks with the banks.
- The timing of every ULA/CPU meeting, the snow and both kinds of late
  timings are checked against programs filmed on real machines (06 §2-3,
  test_zx zx_hardware).
- The AY's output is the mean of the generators' steps in each output
  frame. Its I/O port A reads what the chip drives ANDed with what the
  128K's sockets drive (`zx_serial`): FFh as an input with nothing
  plugged in; with a serial device, DTR ready and its data. The keypad's
  socket has nothing on it (the ROM finds no keypad).
- The Inves Spectrum+'s oddities are devices of its model (D-070: RAM
  under the ROM, OUT ANDed with RAM, the interrupt's write, the Kempston
  on A5, issue 3); its picture starts before /INT, so the ULA's first
  block's T-state may be below 0: the next picture's top border is drawn
  at the frame's end.
- Turbo Sound is a device of the model (`ZX_DEVICE_TURBO_SOUND`, the
  Pentagon's): `ZxMachine.ay` holds both chips, `ay_chip` the one ports
  FFFDh and BFFDh reach (FFh or FEh written to FFFDh choose it); each
  chip renders its own half of the output.

Limitations:
- Models: the 48K, the 128K (the +2 runs as a 128K with its own ROMs,
  D-070), the Inves Spectrum+ (as ZEsarUX describes it: no Inves
  measured; ZEsarUX's border snow and colour delay not done; snapshots
  and the debugger do not keep or show its RAM under the ROM) and the
  Pentagon 128 with the 128K's ROMs or its own, its timings
  libspectrum's (no picture of a real Pentagon to compare with, 06 §3);
  no +2A/+3, Pentagon 512/1024 or other clones. The board's
  issue is a setting (`ZxUla.issue2`, kept in Z80 snapshots): with no
  tape, bit 6 of port FEh reads the EAR output on issue 3 (the default)
  and 1 on issue 2, which early programs that compare the whole byte
  need (the original Abu Simbel Profanation). Issue 2's real 0 when both
  EAR and MIC outputs are low is not modelled.
- Disks: only MFM tracks of 6250 bytes at most (UDI's FM, weak bits and
  compressed tracks, TD0's FM tracks are refused; a track whose sectors
  cannot fit in a revolution is refused; with FM selected the controller
  finds nothing, and a track it writes is unreadable); FDI cannot tell
  size codes 6 and 7's CRC flags from its no-data and deleted bits (taken
  as good); TD0 has no ID CRC errors and sectors without an ID are left
  out; SCL's sum is not checked (wrong sums are common); an opcode
  fetched at 3D00h-3DFFh pages TR-DOS in only as a whole instruction's
  first fetch (an opcode after a DD/FD prefix there does not); a
  snapshot taken during a disk command keeps the controller's registers,
  not the command (it restarts idle).
- The snow that crashes some 128K boards is shown, not the crash (it
  depends on the board).
- Snapshots: SNA, Z80 and SZX of both models; Q and the EAR/MIC output
  bits are in none of them (MEMPTR only in SZX), and an SNA keeps no AY
  registers (the 128K's starts with them cleared). None has Turbo
  Sound: they keep the first AY; the second is reset by a load and the
  first is the one chosen (players write every register each frame).
- Tapes: a tape put in does not load by itself: the ROM's loader (LOAD
  "") starts it, or any loader once it reads the tape (Detect loaders, on
  by default: reads of port FEh as an edge loop makes them, B one up or
  down each time, within 500 T-states, ten running); it stops at its end,
  at a stop block, or when no loader has read it for 2 s (the ROM's
  LD-START waits 1 s without reading). The heuristic is Fuse's kind: a
  program polling the keyboard in a loop counting B down (DJNZ around an
  IN) can start a tape too. Fast load reads a standard block whole only
  from its start or its pilot tone. The tape is heard through the speaker
  (the beeper takes each edge at its time while sound is on); a block
  loaded by fast load makes no sound. Blocks the ROM's trap cannot load
  (turbo, custom loaders) are not loaded at once: the front end runs the
  machine at full speed while `zx_machine_loading` (zx51 with Fast load).
- Debugging: breakpoints on execution, memory (CPU addresses or a bank's
  bytes), ports and interrupts (the machine's watches, nothing per access
  without them); a step over the ROM's RST 28h comes back after the
  calculator's literals up to their first end-calc (zx_debug.h).
