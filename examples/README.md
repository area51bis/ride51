# Examples

Each folder is a RIDE51 project: open its `ride51.json` (File ▸ Open, or
`ride51 examples/<folder>/ride51.json`), then Build, Run or Debug. The
toolchain a project uses is installed from Tools ▸ Platforms and tools.

## MS-DOS

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `dos/nasm-palette/` | NASM (.COM) | Mode 13h, a palette rotated with the vertical retrace, text with the BIOS font. Esc quits |
| `dos/nasm-sound/` | NASM (.COM) | Mode X (320x240, two pages flipped), a tune on the AdLib, a sound effect played by the Sound Blaster through DMA. Space: laser; Esc quits |
| `dos/watcom-palette/` | Open Watcom (real mode) | The palette rotation in C: two sources, a header, inline assembly. Esc quits |
| `dos/watcom32-plasma/` | Open Watcom (DOS/4GW) | 32-bit protected mode: a flat VGA pointer, megabytes from `malloc`, a keyboard interrupt handler; a double-buffered plasma. Esc quits |
| `dos/djgpp-fire/` | DJGPP | 32-bit protected mode through DPMI: the VGA through a near pointer, ports with `<pc.h>`, `uclock()`; fire in mode 13h. Any key quits |
| `dos/watcom-cga/` | Open Watcom (real mode) | The CGA's graphics: mode 4 (320x200, 4 colors) in its interleaved memory, its two palettes, the background and bright colors (INT 10h AH=0Bh); mode 6 (640x200, 2 colors); text through the BIOS. Space: the next; Esc quits |
| `dos/watcom-ega/` | Open Watcom (real mode) | The EGA's and VGA's planar modes 0Dh, 10h and 12h: write mode 2 and the bit mask, the map mask, a block copied through the latches (write mode 1) and kept beyond the screen. Space: the next mode; Esc quits |
| `dos/watcom-textmodes/` | Open Watcom (real mode) | Text straight into B800h in 40 x 25, 80 x 25, 80 x 50 (the 8x8 font) and VESA's 132 x 60; the size from the BIOS's data area, 16 backgrounds instead of blinking, the cursor hidden. Space: the next; Esc quits |
| `dos/watcom-mouse/` | Open Watcom (real mode) | A paint program in mode 12h with the mouse driver (INT 33h): its cursor shown and hidden around drawing, its position and buttons, its area. Esc quits |
| `dos/watcom32-vesa/` | Open Watcom (DOS/4GW) | VBE 2.0 from 32 bits: real-mode calls through DPMI, the card's modes; 640x480 in 256 colors through the banked window, in 16 and 32-bit color through the linear frame buffer; the ROM's font. Space: the next; Esc quits |
| `dos/watcom-sb16/` | Open Watcom (real mode) | The Sound Blaster 16 by hand, no library: BLASTER, the DSP's version, 16-bit stereo sound through auto-initialized DMA (each half filled as the other plays), the OPL3's stereo chords. Esc quits |
| `dos/djgpp-allegro/` | DJGPP + Allegro | A game's skeleton with Allegro 4: 640x480 in 16-bit color, double buffering, sprites, a timer for a steady speed, the mouse. Click: a ball; Esc quits |

## ZX Spectrum

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `zx/sjasmplus-hello/` | SjASMPlus | Text with the ROM's font, the border changing each frame; how a source saves the program where RIDE51 says (`RIDE51_OUTPUT`, `RIDE51_SNA`...) |
| `zx/sjasmplus-128k/` | SjASMPlus (zx128) | The 128K's memory through port 7FFDh: a byte written in each of the eight banks and read back; two screens (banks 5 and 7), a wave drawn in the hidden one and swapped at the frame, without flicker |
| `zx/sjasmplus-border/` | SjASMPlus | Interrupt mode 2 (a 257-byte table) and the beam: the border changed every 224 T-states, a color a line, the bands moving down |
| `zx/z88dk-rainbow/` | z88dk (sccz80, classic library) | Color bands moved in the attributes each frame, the border with them, text through the ROM. A key stops and starts them |

## Amstrad CPC

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `cpc/sjasmplus-hello/` | SjASMPlus (a .cdt) | Text in mode 1 through the firmware's jumpblock, the border changing each frame; how a source saves the program where RIDE51 says (`RIDE51_OUTPUT`, `RIDE51_CDT`...) |
| `cpc/sjasmplus-rasters/` | SjASMPlus (a .cdt) | Rasters: the Gate Array gives pen 0 a color on each line after the VSYNC (64 microseconds counted in NOPs), the bands behind the text |
| `cpc/sjasmplus-scroll/` | SjASMPlus (a .cdt) | The CRTC's hardware scroll: R12 and R13 moved each frame, no byte copied; the arrows choose the way |
| `cpc/z88dk-lines/` | z88dk (sccz80, classic library; a .dsk) | Lines and a circle with `<graphics.h>`, text with `printf`; a key draws them again |

## Z51

Each one source for every machine Z51 supports, one target each (Project
▸ Target, or Build ▸ Build all targets to build them all): the library
gives both machines the same names (`clear_screen`, `print`,
`draw_line`, `SCREEN_W`, `COLUMNS`, `ScreenX`...); behind `#if CPC` only
the colors (the Spectrum's attributes, the CPC's pens) and the graphics,
each machine's and mode's own bytes.

| Folder | Targets | What it shows |
|--------|---------|---------------|
| `z51/lines/` | `zx48`, `zx128`, `cpc6128` | Lines drawn with XOR bouncing off the screen's edges: `ScreenX` for an x coordinate, `SCREEN_W`, `draw_line` |
| `z51/bounce/` | `zx48`, `cpc6128` | Sprites drawn with XOR, an array of structs walked by address, pointers to fields |
| `z51/clock/` | `zx48`, `cpc6128` | An `interrupt fn` counting 50 times a second, text placed with `COLUMNS` and `ROWS` |
| `z51/snake/` | `zx48`, `cpc6128` | A board of the screen's cells in an array, each drawn by clearing it in its color; an enum and a `when`, the keyboard, random numbers. Q A O P steer |
| `z51/colors/` | `zx48`, `cpc-mode0`, `cpc-mode1`, `cpc-mode2` | Every color the screen shows at once: the Spectrum's 8, normal and bright; the CPC's pens in each mode (16, 4, 2), their colors turned without drawing again. The mode is the target's (`CPC_MODE`) |
| `z51/sprite/` | `zx48`, `cpc6128`, `cpc-mode0` | A masked sprite moved with Q A O P over a picture: `save_rect` keeps what is under it, `restore_rect` puts it back; the ship in each machine's and mode's own bytes (the CPC's in three pens) |
| `z51/text/` | `zx48`, `cpc6128`, `cpc-mode0` | The text functions: `print`, `print_tall`, `print_big`, `print_num`, `print_hex_word`, a word on a sine wave with `print_px_xor` and `int_sin`, a 6-digit BCD score (`bcd_add`, `bcd_to_text`) |
| `z51/tune/` | `zx128`, `cpc6128` | A tune in three voices on the AY chip, both machines' (`ay`, `notes`), moved on by an `interrupt fn`. SPACE stops and starts it |

The CPC's targets make a disk (`.dsk`).

The examples are built and run by the project's tests, so they keep working
as RIDE51 changes.
