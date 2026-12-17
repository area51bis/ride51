# emu/pc — the PC machine

Part of `pccore` (D-011, D-050: linked only into `ride-dos` and the tests). C99 (D-017). Prefix (D-030): `pc_` / `Pc` / `PC_`.

An AT-class PC with an SVGA (S3 Trio64), a VGA, an EGA or a CGA (07, D-048 step 2, D-058): the CPU of `emu/x86`, memory,
and the chipset, wired together and run against the scheduler of
`emu/common`.

| File | Contents |
|------|----------|
| `pc_machine.h/.c` | The machine: memory map, port map (a table per port), the system ports 61h and 92h, A20 and CPU reset wiring, traps for HLE layers, the run loop |
| `pc_pic.h/.c` | The two 8259A interrupt controllers |
| `pc_pit.h/.c` | The 8254 timer, computed from emulated time (no per-tick work) |
| `pc_kbc.h/.c` | The 8042 keyboard controller and an MF2 keyboard |
| `pc_speaker.h/.c` | The PC speaker: port 61h and counter 2, integrated exactly per frame |
| `pc_opl.h/.c` | The YM3812 (OPL2) and YMF262 (OPL3): operators, envelopes, waveforms, rhythm mode, 4-operator pairs, stereo, timers and status; 49716 samples a second interpolated to the mix |
| `pc_dma.h/.c` | The two 8237A DMA controllers and the page registers; devices move data in their own time |
| `pc_sound.h/.c` | The machine's sound card, whichever it is: its ports, its FM chips, BLASTER |
| `pc_sb.h/.c` | The Sound Blaster family's DSP (2.01, 3.00, 3.02, 4.05: 8 and 16-bit, mono and stereo, ADPCM, input, high speed) and its stereo DAC |
| `pc_sb_mixer.c` | The SB Pro's CT1345 and the SB16's CT1745 mixers: volumes, the SB16's IRQ and DMA selects |
| `pc_kbc_mouse.c` | The PS/2 mouse on the 8042's auxiliary port |
| `pc_gameport.h/.c` | The game port (201h): two joysticks' one-shots timed from the CPU's clock, their buttons |
| `pc_rtc.h/.c` | The MC146818 clock and CMOS memory, and the calendar conversions |
| `pc_video.h/.c` | The machine's adapter, whichever it is: picture, text and screen memory for front ends and drivers; adapter names |
| `pc_vga.h/.c` | VGA registers, the four planes and the CPU's access to them (latches, read and write modes), timing; the EGA as a model of it (no DAC, write-only registers, its clocks and colors) |
| `pc_vga_draw.c` | What the VGA and EGA show: text, 16-color planar, CGA 4-color and 256-color pictures, drawn line by line as the beam passes |
| `pc_s3.c` | The S3 Trio64's extensions as a model of the VGA: locks, identification, bank, enhanced mapping, linear frame buffer, clock synthesizer |
| `pc_cga.h/.c` | The CGA: 6845, mode and color select registers, 16 KB, its character ROM; text and both graphics modes |
| `pc_raster.h/.c` | A frame drawn line by line as the beam passes (shared by the adapters) |
| `pc_font.h/.c` | Code page 437 in 8, 14 and 16 lines from the project's font (the BIOS's fonts, the CGA's ROM) |
| `pc_debug.h/.c` | The machine as a target of the RIDE51 debug protocol: description, registers, memory, disassembly, breakpoints, stepping goals |

Design notes:
- Devices never run per instruction or per tick: their state is computed
  from the time when a port is read, and their outputs that matter
  (counter 0's edges, the keyboard's next byte, the clock's interrupts)
  are events.
- The master timeline is the CPU's cycle count, so the CPU runs without
  conversions; a device that schedules something sooner during a run cuts
  the run there (`x86_cpu_limit_run`).
- Devices are programmed only through their ports, by programs and by the
  HLE BIOS alike; their structs are public for tests and debuggers.
