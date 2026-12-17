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
| `zx/sjasmplus-128k/` | SjASMPlus (zx128) | 128K memory through port 7FFDh: a byte written in each of the eight banks and read back; two screens (banks 5 and 7), a wave drawn in the hidden one and swapped at the frame, without flicker |
| `zx/sjasmplus-border/` | SjASMPlus | Interrupt mode 2 (a 257-byte table) and the beam: the border changed every 224 T-states, a color a line, the bands moving down |
| `zx/z88dk-rainbow/` | z88dk (sccz80, classic library) | Color bands moved in the attributes each frame, the border with them, text through the ROM. A key stops and starts them |

## Amstrad CPC

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `zx81/sjasmplus-hello/` | SjASMPlus (a .p) | The new project's ZX81 program: its system variables and BASIC written in the source, the code in a REM line printing with the ROM's PRINT |
| `zx81/z88dk-lines/` | z88dk (sccz80, classic library; a .p and a .o) | Lines and a circle in the block graphics, for the ZX81 and the ZX80 |
| `zx80/sjasmplus-hello/` | SjASMPlus (a .o) | The new project's ZX80 program: the code after the last BASIC line, the ROM's PRINT with its print position in the alternate registers |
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
| `gg/sjasmplus-hello/` | SjASMPlus (a .gg) | The Master System's hello on a Game Gear: colors of 12 bits (two bytes each), the name table cleared of the BIOS's tiles, the message in the LCD's middle |
| `gg/z88dk-pad/` | z88dk (sccz80, classic library; a .gg) | The pad and Start (port 00h) read each frame, text in the LCD's 20 × 18 characters, a ball kept in the screen; Start turns the background through the 4096 colors |
| `sg1000/sjasmplus-hello/` | SjASMPlus (a .sg) | The TMS9918's graphics I mode set up by hand (no BIOS): the letters' patterns, their colors, the message in the middle |
| `sg1000/z88dk-keys/` | z88dk (sccz80, classic library; a .sg) | The first joystick read each frame, a star moved with it; on the SC-3000 (its model in the project) the key pressed, the 8255 set as BASIC does |
| `coleco/sjasmplus-hello/` | SjASMPlus (a .col) | The SG-1000's hello as a ColecoVision cartridge: its header at 8000h, the NMI's vector, the VDP's status read in it |
| `coleco/z88dk-keypad/` | z88dk (sccz80, classic library; a .col) | The first controller's stick and buttons read each frame, a star moved with it, the key held on its keypad; the text in the BIOS's characters |
| `sms/z51-tiles/` | Z51 (a .sms, its code in the ROM) | Tiles of 16 colors scrolled under two fixed rows of text, a sprite moved by pad 1, a tune on the PSG, the pause button |

## NES

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `nes/cc65-pad/` | cc65 (a .nes, NROM) | The library's `conio` on the screen, pad 1 read each frame by a function in assembler (ca65) called from C: what is held |
| `nes/asm6f-hello/` | asm6f (a .nes, NROM) | A whole cartridge in one source: its iNES header, the PPU started, a palette, a message's tiles of bit rows, the vectors |

## Commodore 64

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `c64/cc65-joystick/` | cc65 (a .prg) | The library's `conio` on the screen, the joystick in port 2 read by a function in assembler (ca65) called from C: what is held, the border red while fire is held |

## Atari 8-bit

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `atari/cc65-joystick/` | cc65 (a .xex) | The library's `conio` on the screen, joystick 1 read by a function in assembler (ca65) called from C: what is held, the border red while the trigger is held |
| `atari/mads-rainbow/` | MADS (a .xex) | The classic rainbow: each line's colors written as ANTIC draws it (WSYNC, VCOUNT), moving with the frame; text in the screen's codes from an included file (`icl`, `.proc`, `.local`). Joystick 1's trigger freezes it |

## SNES

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `snes/ca65-sprite/` | cc65 (ca65 and ld65; a .sfc, LoROM) | A whole cartridge in assembler with its map (`snes.cfg`): a sprite moved by pad 1's directions, the pads' auto-read, OAM sent by DMA in each vertical blank |

## Mega Drive

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `md/gas-sprite/` | GCC for the 68000 (GNU as; a .bin) | A whole cartridge in assembly with its `md.ld`: the vectors and the header, the TMSS, the VDP set up by its ports, tiles and palettes written, a sprite moved by pad 1 (A faster) over a plane that scrolls |
| `md/gcc-bars/` | GCC for the 68000 (C and GNU as; a .bin) | C on the 68000: a start in assembly (the vectors, the variables cleared and copied), color bars turned through the palette each frame, Start stops them; libgcc's division |
| `md/sgdk-pad/` | GCC for the 68000 with SGDK (C; a .bin) | SGDK's library and boot: a sprite of tiles made in C moved by pad 1, the buttons held written with its font, the background's color by A, B and C |

## Game Boy

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `gb/rgbds-pad/` | RGBDS (a .gb) | Two sources linked: a sprite moved by the D-pad once a picture, woken from HALT by VBlank's interrupt; the pad read by a routine of `pad.asm` |
| `gb/gbdk-pad/` | GBDK-2020 (C; a .gb) | The same in C: the sprite's position in a struct, moved by a function of `pad.c` |
| `gb/z51-window/` | Z51 (a .gb) | The window: a map of its own over the background, which scrolls a pixel a frame while the window's rows stay |

## Z51

Each one source for every machine Z51 supports, one target each (Project
▸ Target, or Build ▸ Build all targets to build them all): the library's
common modules (`screen`, `text`, `graphics`, `keys`, `sound`) give
every machine the same names (`clear_screen`, `print`, `draw_line`,
`SCREEN_W`, `COLUMNS`, `ScreenX`...); behind `#if` only what is each
machine's, through its own prefixed names (the colors and the border:
`zx_set_attr`, `cpc_set_pen_color`, `tms_set_ink`), and the graphics,
each machine's and mode's own bytes.

| Folder | Targets | What it shows |
|--------|---------|---------------|
| `z51/lines/` | `zx48`, `zx128`, `cpc6128`, `msx`, `sg1000`, `zx81` | Lines drawn with XOR bouncing off the screen's edges: `ScreenX` for an x coordinate, `SCREEN_W`, `draw_line` |
| `z51/clock/` | `zx48`, `cpc6128`, `msx`, `sms`, `gg`, `sg1000`, `coleco`, `nes`, `c64`, `snes`, `zx81`, `gb` | An `interrupt fn` counting 50 times a second, text placed with `COLUMNS` and `ROWS` |
| `z51/snake/` | `zx48`, `cpc6128`, `msx`, `sms`, `sc3000` | A board of the screen's cells in an array, each drawn by clearing it in its color; an enum and a `when`, `input`, random numbers. Player 1's input steers (O P Q A at the start) |
| `z51/colors/` | `zx48`, `cpc-mode0`, `cpc-mode1`, `cpc-mode2`, `msx`, `sms`, `sg1000` | Every color the screen shows at once: Spectrum's 8, normal and bright; CPC pens in each mode (16, 4, 2) and Master System's two palettes (32 of 64), their colors turned without drawing again. The mode is the target's (`CPC_MODE`) |
| `z51/mask/` | `zx48`, `cpc6128`, `cpc-mode0`, `msx`, `sg1000` | A masked graphic moved by player 1's `input` (O P Q A at the start) over a picture: `save_rect` keeps what is under it, `restore_rect` puts it back; the ship in each machine's and mode's own bytes (CPC's in three pens) |
| `z51/text/` | `zx48`, `cpc6128`, `cpc-mode0`, `msx`, `sms`, `sg1000` | The text functions: `print`, `print_tall`, `print_big`, `print_num`, `print_hex_word`, a word on a sine wave with `print_px_xor` and `int_sin`, a 6-digit BCD score (`bcd_add`, `bcd_to_text`) |
| `z51/tune/` | `zx128`, `cpc6128`, `msx`, `sms`, `gg`, `sg1000`, `coleco`, `nes`, `c64`, `snes`, `gb` | A tune in three voices on the sound chip (`sound`, `notes`), moved on by an `interrupt fn`. Player 1's button 1 (SPACE at the start) stops and starts it |
| `z51/sprites/` | `zx48`, `cpc6128`, `msx`, `sms`, `gg`, `sg1000`, `coleco`, `c64`, `atari`, `gb`, `nes` | A ship moved by player 1's `input` and bouncing balls as the common sprites; one `ship.png` and one `ball.png` in `res/`, made for each machine as it is built (`import "res"`) |
| `z51/sprites-variants/` | the same | The same program, each machine's images drawn for it in `res-<platform>/` (`res-zx/` of one color, `res-cpc/` in its pens) |

CPC targets make a disk (`.dsk`).

The examples are built and run by the project's tests, so they keep working
as RIDE51 changes.
