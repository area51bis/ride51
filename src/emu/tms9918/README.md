# emu/tms9918 — the TMS9918 family

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `tms_` / `Tms` / `TMS_`.

The Texas Instruments video display processor of the MSX1 (16 §4,
D-098), which the ColecoVision and SG-1000 use as it is, and the chips
that extend it: Sega's, the Master System's 315-5124 and 315-5246 (17 §4,
D-099) and the Game Gear's 315-5378 (its CRAM 12 bits a color, two bytes an
entry; 17 §9, D-115), and Yamaha's V9938, the MSX2's (16 §12, D-100). Each chip a row of data (`tms_chips`); the machine wires its two
ports and its /INT (and the Sega chips' counters, the beam's place for a light gun).

| File | Contents |
|------|----------|
| `tms9918_mode4.c` | The Sega chips' mode 4: the background (tiles of 4 bits, flips, palettes, priority; the scrolls, their holds, the left column's mask; 192, 224 and 240 lines), 64 sprites (eight a line, the ninth's flag, collisions, the shift, 8 × 16, the zoom: the 315-5124's of four); a line built a tile row at a time (eight pixels in a 64-bit word), turned by the scroll; CRAM indices, turned into colors as the line is copied, so a CRAM write lands at its pixel without building the line again; made from a `TmsMode4` view (VRAM, the registers, the scrolls), so the Mega Drive's VDP makes its mode 4 lines with it |
| `tms9918_v99.c` | The V9938's own: graphics 4-7 (their pages, the blink's and E/O's; 6 and 7's interleaved VRAM), sprites mode 2 (a color a line, CC, IC, EC, eight a line; collisions) |
| `tms9918_cmd.c` | The V9938's command engine: R32-R46, its thirteen commands in graphics 4-7 with the logical operations, the CPU's transfers (R44, S7), S2's CE, TR and BD, S8-S9; one VRAM access a step in the chip's slots, run with the picture |
| `tms9918_internal.h` | What the files share (a pattern byte's eight pixels in a 64-bit word, the tables' addresses, the interleaved addresses) |
| `tms9918.h/.c` | The chips as data (lines, TV system, Sega's parts); the Sega chips' control port (codes, eleven registers, CRAM writes), the line interrupt, the V counter's tables and the H counter's latch, the frame by the mode's lines; 16 KB of VRAM, the control port's latch and the read-ahead buffer; graphics 1 and 2, multicolor and text, the undocumented mixes; 4K mode's addresses; 32 sprites (four a line, the fifth's flag, collisions, magnification, early clock); the status and /INT; the CPU's accesses in the chip's slots; the picture drawn lazily, line by line, with the borders; 60 Hz (262 lines) and 50 Hz (313); the V9938 (16 §12): 128 KB, 47 registers, the palette and indirect register ports, status registers 0-9, R9's frame (212 lines, PAL), the line interrupt, the vertical scroll, TP and SPD, text 2 and its blink, its access slots (two requests waiting), a picture twice as wide, the collision's place (S3-S6) |

Sources: Charles MacDonald's Sega Master System VDP documentation
(2002: the line layouts, the counters, the interrupts, the codes, the
315-5124's differences) and SMS Power's pages (registers, palette); the TI data manual (TMS9918A/TMS9928A/TMS9929A, 1982): the
registers, the line and frame tables (3-3), the colors (2-3); openMSX:
the CPU's access slots by mode, the 28 ticks before a request's first
slot, the moment F is set, the fifth sprite's rules, the undocumented
mixes (CharacterConverter) and 4K mode's address bits (VDPVRAM); for the
V9938 its registers' masks, the tables' masks (VRAMWindow), its slots
(VDPAccessSlots) and the CPU's requests in them (VDP: when one is lost or
waits behind another, a read taking the one before), its frame, line interrupt and status registers (VDP),
its bitmap modes (BitmapConverter, VDPVRAM), its command engine
(VDPCmdEngine: the commands, their clipping and steps' times), sprites mode 2
(SpriteChecker, SpriteConverter), its palette after a reset and
graphics 7's sprite colors (the V9938 data book, appendix 8, page 98).

Design notes:
- Time is the 21.477 MHz master clock's ticks (4 a pixel); the machine
  says how many its own unit is.
- What follows from the registers (the mode, the CPU's slot tables) is
  kept as they change, not worked out at each access.
- The V9938's picture is 568 columns, two a pixel: the 512-wide modes'
  lines are built a half pixel a byte, the others a pixel a byte and
  copied twice.
- A line is built whole from the registers and VRAM of the moment and
  its columns copied as time passes; a change drops it, so the rest of
  the line is built again from the change's pixel.
- Sprites are evaluated once a line, when its first pixel is drawn;
  mode 4's as the V counter steps (an event of the line), the ninth's
  flag then, the display on or off; its border lines' only for their
  collisions.
- 4K mode: `vram` is kept by the addresses of the mode R1 chooses, so
  it is reordered when R1's bit 7 changes and read as it is otherwise
  (a debugger sees VRAM by the current mode's addresses).

Limitations:
- The Sega chips: the moments within a line of the V counter's step,
  F, /INT and the line counter are FluBBa's VDP test's (17 §3), with
  /INT a few T-states later than it measures it (the CPU here takes an
  interrupt sooner than a Z80); mode 4's collisions in the borders are
  the SMS1's (the 315-5246's not checked); a
  change of the mode's lines takes effect from the next frame; the status's
  low 5 bits read 0 (not driven on a real chip); R6's masks on the
  315-5124 are not made; their VRAM accesses are made at once.
- The undocumented mixes follow openMSX, which has not measured them on
  a TMS99x8: the stripes' place in the line is text's; their access
  slots are graphics 1's (M2 + M3, M1 + M2) and text's (M1 + M3).
- The external video input (R0 bit 0) is ignored.
- Reading the status just as F is set (openMSX's window, a V9938's
  measurement) does not lose the flag.
- A sprite's attributes changed in the middle of its line are taken from
  the next line (the evaluation is once a line).
- The V9938: R18's vertical adjust moves the picture, not the line interrupt's
  line nor the frame's (openMSX moves them too); fast blink, B/W, light pen and
  mouse are not made; text's line interrupt at the graphics modes' right
  border; R9's 1365-tick lines; the CPU's transfers made at once; its sprites' flags set as the line is
  drawn.
