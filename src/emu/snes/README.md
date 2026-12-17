# emu/snes — the Super Nintendo

Library `snescore` (D-011). C99 (D-017). Prefix (D-030): `snes_` / `Snes` / `SNES_`.
Design: [20-emulator-snes.md](../../../docs/20-emulator-snes.md) (D-138).

| File | Contents |
|------|----------|
| `snes_model.h/.c` | The models as data: NTSC, PAL (master clock, lines) |
| `snes_cart.h/.c` | ROM files: the header found by its score, the copier's header, SRAM, the region; LoROM, HiROM and ExHiROM maps as rows of data, the coprocessors' boards' rows before them; mirroring; the coprocessor and its firmware (by the title, or appended to the ROM) |
| `snes_dma.h/.c` | The 5A22's eight DMA and HDMA channels: registers, transfers, HDMA's tables |
| `snes_ppu.h/.c` | The PPU's registers and ports (VRAM, OAM, CGRAM, their latches and access windows), the latched counters, drawing lazily up to the dot a write lands on, the picture (512 × 478, BGR555) |
| `snes_ppu_render.c` | The PPU's drawing: backgrounds (modes 0-6, offset-per-tile, hi-res), Mode 7, sprites (range and time), windows, mosaic, color math with the main and sub screens, the hi-res left halves, brightness |
| `snes_ppu_internal.h` | What the PPU's two files share |
| `snes_apu.h/.c` | The APU's board (the S-SMP): the SPC700 (`emu/spc700`) and the S-DSP (`emu/sdsp`) on its 64 KB, the IPL ROM (RIDE51's own by default), the timers, the ports to the CPU, CONTROL and TEST, its own clock; the samples mixed into the machine's sound |
| `snes_ipl.s` | RIDE51's own IPL ROM for the APU (D-145), in SPC700 assembly: its bytes are `snes_apu.c`'s `snes_apu_ipl_own` |
| `snes_necdsp.h/.c` | NEC's DSPs' board (`emu/upd7725`): the firmware by the title (DSP-1 to 4, ST010, ST011), the oscillator on the master clock, run behind the CPU, its ports and RAM |
| `snes_superfx.h/.c` | The Super FX's board (`emu/gsu`): its oscillator on the master clock, the ROM and RAM shared with the CPU (the vectors' table while the GSU has the ROM, the RAM open while it has it), its IRQ |
| `snes_sa1.h/.c` | The SA-1's board: a second 65816 (`emu/w65816`) at half the master clock, the Super MMC (the CPU's ROM pages through it too), the BW-RAM (its windows, bitmap view and protection), the I-RAM, the interrupts both ways with their vectors, the timer, DMA and character conversion, the arithmetic unit, the bit reader |
| `snes_obc1.h/.c` | The OBC1's board: its RAM, the sprite table in it through 1FF0h-1FF6h |
| `snes_sdd1.h/.c` | The S-DD1's board: its registers, the ROM's windows, the decompressor on a DMA from C0h-FFh |
| `snes_srtc.h/.c` | Sharp's S-RTC: its nibble protocol, the date counted in emulated seconds from the front end's time, kept with its moment on the host |
| `snes_cx4.h/.c` | The Cx4's board: the HG51B (`emu/hg51b`) with its firmware's data ROM on the ROM's and RAM's bus, its data RAM and interface at 6000h-7FFFh, run behind the CPU, the ROM lent while it runs, its IRQ |
| `snes_st018.h/.c` | The ST018's board: the ARM (`emu/arm`) with its firmware and RAM, its bridge to the CPU at 3800h-38FFh (a byte each way, the signal, the status, the reset and its delay), run behind the CPU |
| `snes_spc7110.h/.c` | The SPC7110's board: the program and data ROMs through its banks, the RAM, the decompression unit, the data port, the arithmetic unit, their time |
| `snes_ertc.h/.c` | Epson's RTC-4513: its serial interface, the registers with the chip's carries, counted lazily in emulated time from the front end's |
| `snes_pad.h/.c` | The controller ports (their devices as a table: none, the standard pad), 4016h's latch, the bits shifted out, the 5A22's auto-read by its edges into JOY1-JOY4 |
| `snes_machine.h/.c` | The machine: the 65816 (`emu/w65816`) on 4 KB pages with access times, the cartridge's coprocessor as a table of operations by its chip, the 5A22's registers, the multiplier and divider, the frame's timing, NMI and the H/V timers' IRQ, the DRAM's refresh, DMA's and HDMA's halts, the work RAM and its port, the B bus as a table of handlers; breakpoints (the CPU's marks) and watches (the watched pages through the bus) |
| `snes_debug.h/.c` | The debug target (D-050) on `emu/w65816debug`: the PPU's and 5A22's registers, the counters; the spaces (memory, the work RAM, the ROM, the SRAM, VRAM, CGRAM, OAM, the APU's RAM) and the translations by the CPU's pages |

Design notes:
- The frame's positions are computed from the time since it began (a line
  1364 master cycles, the NTSC's short line); one event a frame, nothing
  per line but the CPU's halts (the refresh, HDMA while it has channels).
- NMI and the timers' IRQ are given to the CPU ahead (the frame's timing
  says when); RDNMI and TIMEUP are read lazily from those times.
- DMA and the CPU read the A bus through the same pages: plain memory by
  pointer, the rest by the machine's decoder.

- The PPU draws a segment of a line when a register is written (at its
  dot: x = (H - 56) / 4), the rest at the line's end; nothing is drawn
  per dot. A background row goes eight pixels at a time (a tile's row
  read once, its pixels a byte each in a 64-bit word); sprites' lines
  are found from a table of each line's sprites, made again only when OAM
  or the sizes change.

- The APU runs behind the CPU, caught up when the CPU touches a port and
  at each run's end: the SPC700 a sample's time at once (whole
  instructions), the S-DSP after each slice and when the SPC700 touches
  it. The timers are counted in closed form when read. Each sample is
  held over its 1/32000 s in the 48 kHz mix (area-weighted).

- The auto-read is set to start by the vblank's event and run edge by
  edge (34, 128 cycles apart) only when something reads or writes what
  it touches (4016h-4017h, HVBJOY, JOY1-4, NMITIMEN) or the frame ends.

- A coprocessor runs behind the CPU, caught up to the CPU's time when the
  CPU touches its ports or RAM and at each run's end; a DSP waiting for
  the CPU costs nothing. The Super FX also every 256 master clocks while
  it runs (its STOP's IRQ that late at most); while it has the ROM, the
  CPU's ROM pages go through the bus (the vectors' table). The SA-1 the
  same; the CPU's ROM pages follow its MMC, its vectors SCNT's.
- A DMA longer than to the next event (the frame's, the vblank's) runs
  them as it goes.

Pending (20 §11):
- OAM and CGRAM written during the picture: dropped; the real chips put
  them where the PPU is reading (with the games that need it).
- The mouse, the multitap and the Super Scope (20 §9): rows of
  `snes_pad`'s table.
- The SA-1's and the CPU's waits when both reach the ROM or the BW-RAM
  at once.
- The Super FX waiting for the ROM or the RAM while the CPU has them
  (SCMR's RON or RAN clear): it reads them meanwhile.
- The IDE's platform (step 7b).

Limitations: the debug target serves the 5A22's 65816 only, not the
coprocessors' CPUs.
