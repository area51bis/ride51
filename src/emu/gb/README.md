# emu/gb — the Game Boy

Library `gbcore` (D-011). C99 (D-017). Prefix (D-030): `gb_` / `Gb` / `GB_`.
Design: [23-emulator-gb.md](../../../docs/23-emulator-gb.md) (D-147).

| File | Contents |
|------|----------|
| `gb_model.h/.c` | The models as data: Game Boy (DMG), Game Boy Pocket (MGB), Game Boy Color (CGB): the boot's state at 0100h (registers, the system counter, the PPU's place, IF, P1, the palettes; the Color's for its cartridges and its DMG mode's), wave RAM, the LCD's shades, the boot ROM's size and SHA-1 |
| `gb_cart.h/.c` | The header (title, the Color's flag, checksums), the types as a table of MBCs: none, MBC1 (and the MBC1M multicarts), MBC2 (its 4-bit RAM), MBC3 (its clock in emulated time), MBC5 (rumble); what a battery keeps (the RAM, the clock in the format other emulators share) |
| `gb_timer.h/.c` | DIV and TIMA lazily from the system counter: TIMA on its bit's falls (DIV's and TAC's writes too), the overflow's cycle and the reload's, the interrupt's time told ahead |
| `gb_serial.h/.c` | SB and SC: the internal clock's transfer on the counter's bit 8 (the Color's fast clock on bit 3), 1s shifted in (no link), the byte told as it starts |
| `gb_pad.h/.c` | P1's matrix and the joypad interrupt's edges |
| `gb_ppu.h/.c` | The PPU: its registers and time (lines, modes, LY and line 153's early 0, LY = LYC, STAT's interrupt line and its rises, VBlank; mode 3 by SCX, the window and the sprites); VRAM and OAM locked; the picture (each line drawn as its mode 3 starts, each pixel at its dot, registers written in mode 3 from the next pixel; the window, sprites and their priorities); the LCD switched off and on; the Color's: CRAM and its registers, the tiles' attributes, master priority, OPRI, the DMG mode's palettes |
| `gb_apu.h/.c` | The APU: two pulses (the sweep), the wave, the noise; lengths, envelopes and the sweep by the frame sequencer on DIV's bit 4 (bit 5 in double speed); NR52's power; wave RAM while playing (the DMG's and the Color's); PCM12/34; the sound mixed and panned per output frame |
| `gb_debug.h/.c` | The debug target (D-050), on `sm83debug`: the SM83's registers, the PPU's line and dot, the banks, the counters; the spaces (memory, ROM, the cartridge's RAM, VRAM, work RAM, OAM, high RAM, the boot ROM) translated as the banks map them |
| `gb_machine.h/.c` | The machine: the SM83 (`emu/sm83`) on 4 KB pages (the ROM's banks, VRAM, the cartridge's RAM when plain, work RAM and its echo), F000h-FFFFh and the MBC's registers through handlers, the I/O registers as a table; the interrupt sources' times given to the CPU and asked again by the scheduler; OAM DMA (its delay, OAM blocked, the bus conflicts); the boot's state, or a boot ROM till FF50h; the Color's: its mode, VRAM's and work RAM's banks, KEY1 and the speed switch, HDMA, STOP; the picture in the model's shades or colors; the APU's sound |

Design notes:
- EmuTime counts dots (4.194304 MHz): the CPU's machine cycle is 4, 2 in
  the Color's double speed (`cpu.unit`).
- The Color's mode is KEY0's, as its boot ROM sets it at FF50h, or
  without the boot ROM the header's flag (143h bit 7); the I/O table is
  the Color's on the Color in either mode, each register saying what it
  does in the DMG mode.
- Every device is lazy: nothing runs per cycle; the CPU raises IF at the
  times the timer, the serial port and the PPU tell ahead. The APU runs
  up to each access and each flush of the sound; with the sound off its
  channels' timers are only counted.
- Without a boot ROM the machine starts at 0100h in the model's state:
  mooneye's boot_regs, boot_div and boot_hwio pass. The state is the one the boot
  ROMs (MAME's dumps) leave when run from power on (test_boot): the
  PPU's dot and, with the counter 8 at power on, DIV's.
- The PPU's dots are those mooneye's ppu tests measure as the CPU reads
  them (its accesses at their cycles' start): mode 3 from dot 84 to 253
  and more, mode 0's interrupt 3 dots after mode 0 reads.

Pending:
- The fetcher's lead: a tile is fetched 8 pixels before it is shown, so
  SCY and the maps written in mode 3 show up to 8 pixels late on the
  hardware (here at the next pixel).
- OAM's corruption on the DMG (16-bit INC, DEC, PUSH, POP in mode 2) and
  the STAT write's spurious interrupt.
- The APU's rarer quirks: the envelope written while it runs (the
  "zombie" mode) and the first frame-sequencer step skipped when the
  APU is switched on with DIV's bit 4 set.
- The Color's DMG mode without the boot ROM: the palettes the boot ROM
  gives unknown titles, not Nintendo's per-title ones.
