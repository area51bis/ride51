# Examples

Each folder is a RIDE51 project: open it (File ▸ Open project, or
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

## MSX

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `msx/sjasmplus-hello/` | SjASMPlus (a .rom) | A cartridge: its "AB" header, text through the BIOS's CHPUT; how a source saves the ROM where RIDE51 says (`RIDE51_OUTPUT`) |
| `msx/z88dk-lines/` | z88dk (sccz80, classic library; a .rom) | Lines and a circle with `<graphics.h>` on SCREEN 2 (`msx_set_mode`); a key draws them again the other way |

## Master System

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `sms/sjasmplus-hello/` | SjASMPlus (a .sms) | A cartridge from 0000h: the VDP in mode 4, two colors, a message's tiles from a font of bit rows; how a source saves the ROM where RIDE51 says (`RIDE51_OUTPUT`) |
| `sms/z88dk-pad/` | z88dk (sccz80, classic library; a .sms) | The library's font and `printf`, pad 1 read each frame: what is held, and a sprite moved with it |
| `sms/z51-tiles/` | Z51 (a .sms, its code in the ROM) | Tiles of 16 colors scrolled under two fixed rows of text, a sprite moved by pad 1, a tune on the PSG, the pause button |

## NES

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `nes/cc65-pad/` | cc65 (a .nes, NROM) | The library's `conio` on the screen, pad 1 read each frame by a function in assembler (ca65) called from C: what is held |
| `nes/asm6f-hello/` | asm6f (a .nes, NROM) | A whole cartridge in one source: its iNES header, the PPU started, a palette, a message's tiles of bit rows, the vectors |

## Z51

Each one source for every machine Z51 supports, one target each (Project
▸ Target, or Build ▸ Build all targets to build them all): the library's
common modules (`screen`, `text`, `graphics`, `keys`, `sound`) give
every machine the same names (`clear_screen`, `print`, `draw_line`,
`SCREEN_W`, `COLUMNS`, `ScreenX`...); behind `#if` only what is each
machine's, through its own prefixed names (the colors and the border:
`zx_set_attr`, `cpc_set_pen_color`, `msx_set_ink`), and the graphics,
each machine's and mode's own bytes.

| Folder | Targets | What it shows |
|--------|---------|---------------|
| `z51/lines/` | `zx48`, `zx128`, `cpc6128`, `msx` | Lines drawn with XOR bouncing off the screen's edges: `ScreenX` for an x coordinate, `SCREEN_W`, `draw_line` |
| `z51/clock/` | `zx48`, `cpc6128`, `msx`, `sms` | An `interrupt fn` counting 50 times a second, text placed with `COLUMNS` and `ROWS` |
| `z51/snake/` | `zx48`, `cpc6128`, `msx`, `sms` | A board of the screen's cells in an array, each drawn by clearing it in its color; an enum and a `when`, `input`, random numbers. Player 1's input steers (O P Q A at the start) |
| `z51/colors/` | `zx48`, `cpc-mode0`, `cpc-mode1`, `cpc-mode2`, `msx`, `sms` | Every color the screen shows at once: the Spectrum's 8, normal and bright; the CPC's pens in each mode (16, 4, 2) and the Master System's two palettes (32 of 64), their colors turned without drawing again. The mode is the target's (`CPC_MODE`) |
| `z51/mask/` | `zx48`, `cpc6128`, `cpc-mode0`, `msx` | A masked graphic moved by player 1's `input` (O P Q A at the start) over a picture: `save_rect` keeps what is under it, `restore_rect` puts it back; the ship in each machine's and mode's own bytes (the CPC's in three pens) |
| `z51/text/` | `zx48`, `cpc6128`, `cpc-mode0`, `msx`, `sms` | The text functions: `print`, `print_tall`, `print_big`, `print_num`, `print_hex_word`, a word on a sine wave with `print_px_xor` and `int_sin`, a 6-digit BCD score (`bcd_add`, `bcd_to_text`) |
| `z51/tune/` | `zx128`, `cpc6128`, `msx`, `sms` | A tune in three voices on the AY chip, both machines' (`ay`, `notes`), moved on by an `interrupt fn`. Player 1's button 1 (SPACE at the start) stops and starts it |

The CPC's targets make a disk (`.dsk`).

The examples are built and run by the project's tests, so they keep working
as RIDE51 changes.
