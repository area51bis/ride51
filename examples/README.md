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

## ZX Spectrum

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `zx/sjasmplus-hello/` | SjASMPlus | Text with the ROM's font, the border changing each frame; how a source saves the program where RIDE51 says (`RIDE51_OUTPUT`, `RIDE51_SNA`...) |
| `zx/z88dk-rainbow/` | z88dk (sccz80, classic library) | Colour bands moved in the attributes each frame, the border with them, text through the ROM. A key stops and starts them |
| `zx/z51-snake/` | Z51 | The attributes as a board read and written as memory, an enum and a `switch`, the keyboard, random numbers. Q A O P steer |
| `zx/z51-bounce/` | Z51 | Sprites drawn with XOR, an array of structs walked by address, pointers to fields |
| `zx/z51-clock/` | Z51 | An `interrupt fn` counting 50 times a second, text and colours |

## Amstrad CPC

| Folder | Toolchain | What it shows |
|--------|-----------|---------------|
| `cpc/sjasmplus-hello/` | SjASMPlus (a .cdt) | Text in mode 1 through the firmware's jumpblock, the border changing each frame; how a source saves the program where RIDE51 says (`RIDE51_OUTPUT`, `RIDE51_CDT`...) |
| `cpc/z88dk-lines/` | z88dk (sccz80, classic library; a .dsk) | Lines and a circle with `<graphics.h>`, text with `printf`; a key draws them again |

The examples are built and run by the project's tests, so they keep working
as RIDE51 changes.
