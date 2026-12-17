# The z51 compiler

Part of the [Z51 manual](README.md).

## Command line

```
z51c [options] FILE.z51
```

| Option | What it does |
|--------|--------------|
| `-o FILE` | The program, by the name's extension: `.sna` (the default), `.tap` or `.bin`; on the CPC `.sna` (the default), `.cdt`, `.dsk` or `.bin`; on the MSX `.rom` (the default), `.cas` or `.bin`; on the Master System `.sms`; on the Game Gear `.gg`; on the SG-1000 and the SC-3000 `.sg`; on the ColecoVision `.col`; on the NES `.nes`; on the C64 `.prg`; on the ZX81 `.p` |
| `--machine zx48\|zx128\|cpc464\|cpc6128\|msx1\|msx2\|sms\|gg\|sg1000\|sc3000\|coleco\|nes\|c64\|snes\|zx81\|atari\|gb` | The machine (default `zx48`) |
| `-O balanced\|speed\|size` | The optimization mode (default `balanced`) |
| `-D NAME[=N]` | A `#define`, as if written in the source |
| `-I DIR` | Also look there for `import` and `#include` |
| `--org ADDR` | Where the program starts (default `0x8000`; on the CPC `0x1000`; on the Master System, the Game Gear, the SG-1000 and the SC-3000 `0x69` with the code in the ROM, else `0xC000`; on the ColecoVision `0x8024`; on the ZX81 `0x4082`) |
| `--code rom\|ram` | Master System and Game Gear: the code in the cartridge's ROM (the default) or copied to the RAM |
| `--mapper nrom\|uxrom\|mmc1\|mmc3` | NES: the cartridge (default `nrom`; `bank { }` needs a mapper) |
| `--pointers near\|far` | SNES: pointers of 2 bytes (the default) or 3, with their bank |
| `--lib DIR` | The library's folder (default: `data/z51/lib` beside `z51c`) |
| `--asm FILE` | Also write the assembly the compiler made |
| `--map FILE` | The symbols: address, kind, size, file and calls |
| `--memory` | Tell what the program takes |
| `--debug FILE` | Types, variables, functions, lines and T-states, as JSON (what the debugger reads) |
| `--deps FILE` | The files the program was made from, as `make` reads them |
| `--symbols FILE` | Only read the program and write its names (JSON), for an editor |
| `--unsaved PATH=FILE` | Read `PATH`'s text from `FILE` (an editor's unsaved text) |
| `--cache DIR` | Where the outputs of [files through commands](03-types-and-data.md#files-through-commands) are kept (default `.ride51/commands`) |
| `--version` | z51's version |

Messages are `file:line:column: error|warning|info: text`, so editors
and RIDE51 jump to them. One in a command's output, which is no file on
disk, is put at its `#include`, the output and its line named:
`main.z51:2:1: error: data.bin | gen, line 1: text`. The exit status is
0 when the program was made.

In RIDE51 the project's build settings set the same options (machine,
mode, defines, include folders, origin), and the editor uses the compiler
itself while you type: the editor and the build never disagree.

## Machines: the Spectrum, the Amstrad CPC, the MSX, the Master System, the Game Gear, the SG-1000, the ColecoVision, the NES, the C64, the SNES and the ZX81

- **zx48**: the program from `--org` (8000h) up, the stack at the top of
  memory (below the user graphics if the program imports `rom`).
- **zx128**: the same, plus banks: `bank N { ... }` puts functions and
  data in bank N (0-7), paged at C000h when they are used. A call into a
  bank goes through a small routine the compiler writes, which pages the
  bank in and back; what a bank holds is named only from that bank's own
  code or through those calls. The stack stays below C000h.

```
bank 3 {
    const LEVEL2: byte[4096] = embed "level2.bin"
    fn load_level2() { ... }
}
```

- **cpc464**, **cpc6128**: the Amstrad CPC. The program takes the
  machine: both ROMs are paged out (the firmware is not called), the
  screen is in the program's mode with the firmware's colors (blue
  paper, yellow, cyan, red; a blue border), the stack under the screen
  (C000h), the code from `--org` (1000h) up to A600h (the firmware's
  memory, which a tape or disk's loading still uses). The mode is
  compiled in: `-D CPC_MODE=0|1|2` (1 by default, the CPC's own at power
  on), and the library is made for it. The modes it may change to as it
  runs are named too: `-D CPC_MODE_n` each, or `-D CPC_MODE=any` (all
  three, starting in mode 1). The compiler defines `CPC_MODE_n` for every
  mode the program has and `CPC_MODES`, their count.
- **msx1**: an MSX1 with 64 KB of RAM (any model: C-BIOS, a real one).
  The BIOS stays in page 0 (a program may call it), the program and its
  data from `--org` (8000h) up to F380h, the BIOS's work area, the
  stack under it. The screen is the program's mode, `-D MSX_SCREEN=0|1|2|3`
  (MSX-BASIC's SCREEN; 2 by default: 256 x 192, graphics II), white on
  dark blue as MSX-BASIC leaves it, set up by the program's start; the
  others it may change to are named as the CPC's: `-D MSX_SCREEN_n`, or
  `-D MSX_SCREEN=any` (all four, starting in SCREEN 2); `MSX_SCREEN_n` and
  `MSX_SCREENS` are defined as the CPC's.
- **msx2**: an MSX2 (C-BIOS MSX2, the NMS 8245), as msx1 with SCREEN 5
  too: 256 x 212 pixels of 16 colors, the V9938's command engine drawing
  and copying for the library. SCREEN 5 by default; `-D MSX_SCREEN=any`
  is SCREEN 0-3 and 5. `MSX2` is defined, as `MSX1` on msx1.
- **sms**: the Master System, a cartridge (no BIOS needed). With
  `--code rom` (the default) the code and the constants stay in the
  cartridge's ROM, from 0069h (the vectors under it) to 7FEFh: 32 KB less
  its header. The variables go in the RAM from C000h: the program's start
  copies those with a value there and clears the rest. An `imm`
  parameter of a Z51 function is then a plain one (the ROM cannot be
  written); an `asm fn`'s is refused, as a variable that has a value and
  `align` or `@`. With `--code ram` the cartridge copies the whole program
  to the RAM (C000h-DFEFh, 256 bytes left for the stack): at most about
  7.9 KB, `imm` as on the other machines. The start-up sets the VDP in
  mode 4 (the names at 3800h, the sprites at 3F00h, their tiles from
  256), clears the VRAM (the palettes are the program's:
  `sms_set_tms_palette()`), turns the display and its interrupt on; the interrupt reads the VDP's
  status (`halt()` waits a frame), the pause button sets a flag the
  library reads.
- **gg**: the Game Gear, a cartridge as the Master System's, `--code rom`
  or `ram` the same. The start-up is the Master System's; it has no
  pause button (Start is read from its port). The program sees the LCD's
  160 x 144 pixels (see the library).
- **sg1000**: the SG-1000, a cartridge (no BIOS). The code and the
  constants are in the ROM from 0069h to BFFFh (48 KB, no mapper: no
  banks), only there: its 1 KB of RAM (C000h-C3FFh) holds the variables
  and the stack (`--code ram` is refused). The screen is the TMS9918's
  mode the program starts in, `-D SG_SCREEN=0|1|2|3` (2 by default), set up
  as the MSX's SCREEN 0-3 and white on dark blue, the others it may change
  to named as the MSX's (`SG_SCREEN_n`, `SG_SCREEN=any`, `SG_SCREENS`). The
  machine has no font: in modes 0 and 1 the library's text puts its own in
  the VRAM. The interrupt and the pause button as the Master System's.
- **sc3000**: the SC-3000, as the SG-1000 with 2 KB of RAM (C000h-C7FFh)
  and its keyboard: the start-up sets its 8255 (the pads are its row 7).
- **coleco**: the ColecoVision, a cartridge from 8000h (its header starts
  it at once, without the BIOS's title). The code and the constants are in
  the ROM from 8024h to FFFFh (32 KB, no mapper: no banks), only there; its
  1 KB of RAM (7000h-73FFh) holds the variables and the stack (`--code
  ram` is refused). The screen as the SG-1000's, `-D COLECO_SCREEN=0|1|2|3`
  (`COLECO_SCREEN_n`, `COLECO_SCREEN=any`, `COLECO_SCREENS`); the text is
  the library's font, not the BIOS's. The VDP's interrupt is the NMI: the
  interrupt fn ends with RETN, and the library holds it by a count (DI
  cannot), taking a frame that came meanwhile when it lets it go.
- **nes**: the NES, its CPU a 6502: by default an NROM cartridge, 32 KB of
  program from 8000h (code and constants; no banks) and the tiles in 8 KB
  of CHR RAM, which the start-up clears. With `--mapper uxrom`, `mmc1` or
  `mmc3`, `bank 0 { ... }` to `bank 14 { ... }` (MMC3: to `bank 30`) are
  16 KB banks paged in at 8000h-BFFFh when they are called, for code and
  constants; the rest goes in the last 16 KB, fixed at C000h (under FFF0h
  on the MMC1 and the MMC3, under FFFAh on UxROM). A call into a bank
  keeps A, X, Y and the flags; the interrupt fn can call into banks too. Its 2 KB of RAM hold the
  zero page (the locals, the compiler's temporaries), the stack (01xxh),
  the sprites' page (0200h) and the variables. The interrupt fn is called
  by the NMI at every frame (60 a second, 50 on a PAL NES or a Dendy), after the library's own work
  (the sprites' DMA, the PPU's memory queued); the CPU has no `in()` or
  `out()`, and an asm fn's registers are `A`, `X`, `Y` and `AX`. The
  defines `NES` and `CPU_6502` (`CPU_Z80` on the other machines).
  Where the code runs from the ROM (`--code rom`, the SG-1000, the
  ColecoVision, the NES, the SNES) `CODE_IN_ROM` is defined: an asm fn
  that writes its own instructions must keep those values in variables.
- **c64**: the Commodore 64, its CPU a 6510 (the 6502's code): a `.prg`
  that `LOAD` puts at 0801h and `RUN` starts (a BASIC line, `10 SYS2061`,
  the program from 080Dh; `--org` higher leaves room after it). The
  program has the RAM up to BFFFh: the start-up switches BASIC and the
  KERNAL out, so the KERNAL's routines cannot be called. The VIC-II sees
  C000h-FFFFh: the screen at C000h, the characters at C800h, sprite shapes
  in blocks 16-31 (C400h), 64-127 (D000h) and 128-254 (E000h), a bitmap at
  E000h. The interrupt fn is the raster interrupt at the bottom of the
  screen, every frame (50 a second, 60 on an NTSC C64); the same `.prg`
  runs on every model. The defines `C64` and `CPU_6502`; `-D C64_SCREEN=3`
  starts it on the bitmap, `4` on the multicolor one (0, the default,
  text), `-D C64_SCREEN_3` and `-D C64_SCREEN_4` (or `C64_SCREEN=any`)
  compile the library for them too.
- **zx81**: the ZX81 with 16 KB: a `.p` that `LOAD ""` loads and runs at
  once. The program (its code, data and variables) is the text of a REM
  in line 10, from 4082h (16514); line 20, `RAND USR VAL "16514"`, calls
  it; then comes the display file. It starts in SLOW mode: the ROM shows
  the screen and the program runs while the ROM draws the margins, about
  a quarter of the time (`zx81_fast()` gives it all of it, nothing shown,
  until `zx81_slow()`). IX and IY are the ROM's: the compiler does not use
  IX, an asm fn must not change them, and `ei()` is an error. The
  interrupt fn runs once a frame in SLOW mode (50 a second), called from
  the ROM's display (a plain function: no registers to keep), never in
  FAST mode; `halt()` waits for the next frame (in FAST mode it returns
  at once). When main returns the screen stays. The define `ZX81`.
- **atari**: the Atari XL/XE (the 800XL, the 65XE, the 130XE, the XEGS):
  a `.xex` that DOS (or the emulator) loads at 2000h and runs. Code and
  data go up to BFFFh. The program switches the OS ROM and BASIC out and
  has the whole machine: the zero page, the screen at C000h (40 x 24
  characters, RIDE51's font at C400h) or the bitmap at E010h, the players
  and missiles at D800h.
  The interrupt fn is the vertical blank's (50 a second, 60 on an NTSC
  one); `halt()` waits for it. The defines `ATARI` and `CPU_6502`.
- **gb**: the Game Boy, its Pocket and the Color: a `.gb`
  cartridge of 32 KB (more with banks) that runs on all of them. The code and constants
  from 0150h, the variables in the work RAM from C000h, the stack at its
  top. The interrupt fn is the vertical blank's (about 60 a second);
  `halt()` waits for it. `in()`, `out()` and IX are not there. The
  defines `GB`, `GAME_BOY` and `CPU_SM83`. It also has banks: `bank 1
  { ... }` to `bank 63 { ... }`, an MBC5 cartridge's 16 KB banks, each
  paged in at 4000h-7FFFh when it is used (code and constants only, as
  the Master System's); with them the program's own code and constants
  must fit under 4000h, and the cartridge is as large as its last bank
  needs (64 KB, 128 KB...).
- **msx1** also has banks: `bank 2 { ... }` to `bank 63 { ... }`, the
  16 KB banks of the cartridge (a MegaROM, ASCII16), each paged in at
  4000h-7FFFh when it is used, the program running in the RAM. As the
  Master System's, they hold code and constants only.
- **msx2** has banks of RAM: `bank 4 { ... }` to `bank 7 { ... }`, the
  memory mapper's segments past the 64 KB the program runs in (an MSX2
  with 128 KB), each paged in at 4000h-7FFFh when it is used; they hold
  variables too. The cartridge fills them as the machine starts.
- On both, banks need a `.rom` (a `.cas` cannot have them).
- **sms** and **gg** also have banks: `bank 2 { ... }` to `bank 63 { ... }`,
  the cartridge's 16 KB banks past its first 32 KB, each paged in at
  8000h-BFFFh when it is used (the same calls and rules as the 128K's;
  bank 2 is there at the start). They are the cartridge's ROM: code and
  constants only (a `var` in a bank is an error), and only with
  `--code rom`.
- The defines `ZX`, `CPC`, `MSX`, `MASTER_SYSTEM` or `GAME_GEAR`, and the machine's name in capitals
  (`ZX48`, `CPC6128`, `MSX1`, `SMS`, `GG`...), tell a program which machine it is
  built for:

```
#if CPC
const TOP = 200
#else
const TOP = 192
#endif
```

- **cpc6128** also has banks: `bank 4 { ... }` to `bank 7 { ... }`, the
  6128's extra 64 KB, each paged in at 4000h-7FFFh when it is used (the
  same calls and rules as the 128K's). With banks the memory always
  there is 1000h-3FFFh and 8000h-A5FFh: the compiler puts each function
  and each variable where it fits, round the window. `RUN"` loads the
  first part; the program's start-up, with the firmware still there,
  loads each bank and the part from 8000h (from a tape, the files after
  the first; from a disk, `NAME.B4`... and `NAME.B2`, NAME being the
  source file's), then takes the machine.

## Outputs: .sna, .tap, .bin; .cdt, .dsk; .rom, .cas; .sms, .gg

- **.sna**: a snapshot, the program running at its start. The Spectrum's
  state is the 48K ROM's where `RANDOMIZE USR` enters a program (system
  variables, BASIC's stack), so ROM routines work.
- **.tap**: a tape a real Spectrum or an emulator loads with
  `LOAD ""`: a BASIC loader (`CLEAR`, `LOAD "" CODE` for each part, the
  banks for zx128, `RANDOMIZE USR`) and the code.
- **.bin**: the bare bytes from `--org`, to put into a program of your
  own.
- **.cdt** (CPC): a tape with the program as one AMSDOS binary file,
  which `RUN"` loads and starts (with banks, their files after it).
- **.dsk** (CPC): the same file on an AMSDOS data disk: `RUN"name`
  (with banks, their files beside it).
- **.sna** (CPC): the memory and the hardware as the program's start
  leaves them (with banks, the 6128's 128 KB).
- **.rom** (MSX): a 16 KB cartridge, or 32 KB when the program (code and
  data) is over 16336 bytes. When the machine starts it, it copies the
  program to the RAM and runs it there. A 32 KB one's copy passes some
  bytes (96 at most) through the RAM after the program's end, so its
  program ends that much under F380h; a larger one is made as a tape.
  With banks the cartridge is a MegaROM (ASCII16) of 128 KB to 1 MB.
- **.cas** (MSX): a tape with the program as one binary file, which
  `BLOAD"CAS:",R` loads and starts (ride-msx starts it at once, even on
  C-BIOS, which has no BASIC).
- **.sms** (Master System): a 32 KB cartridge with the header (`TMR
  SEGA`, its checksum) an export BIOS checks; with banks larger (64 KB to
  1 MB, the banks' room rounded up to a power of two).
- **.gg** (Game Gear): the same cartridge, its header's region a Game
  Gear's (international).
- **.sg** (SG-1000, SC-3000): the ROM as the program made it, no header,
  in steps of 8 KB.
- **.col** (ColecoVision): the cartridge from 8000h, its header the
  program's start-up, in steps of 8 KB.
- **.nes** (NES): an iNES file, CHR RAM: NROM's 32 KB of program; with a
  mapper its banks in order and the fixed one last, their count a power
  of two (32 KB to 512 KB).

`--memory` (and the IDE's build output) tells what the program takes:

```
Memory 8000h-857Eh, 1407 bytes: code 1007, data 38, locals 36, interrupt table 326; 31361 free for the stack (up to FFFFh)
```

With the code in the ROM, the ROM and the RAM apart (the values: those
the start copies to the RAM):

```
ROM 0000h-0120h, 289 bytes: code 175, constants 0, values 9; RAM C000h-C014h, 21 bytes: data 21, locals 0; 8155 free for the stack (up to DFEFh)
```

## Optimization modes

Where a construct has several good translations (a copy unrolled or with
`LDIR`, a `when` as a jump table or as tests, a `repeat` unrolled, a
function called once put in place of its call), the mode chooses:

| Mode | Chooses |
|------|---------|
| `balanced` | The default: fixed rules, measured on a benchmark of programs |
| `speed` | The fewest T-states (but never a way much larger: the program has to fit) |
| `size` | The fewest bytes |

`speed` and `size` weigh the instructions' T-states and bytes as the Z80's
manual gives them; a tie goes to the other measure. Everything else is the
same in the three modes.

`#optimize speed`, `size` or `balanced` on the line before a function gives
that function its own mode; the rest of the program keeps the `-O` of the
command line (or of the project). A program can be fast in its two or three
hot functions and small everywhere else:

```
#optimize speed
fn draw_sprites() { ... }
```

A function called from one place may be put in place of its call: its code
is then its caller's, in the caller's mode.

## Diagnostics and #allow

**Errors** stop the build: syntax, types, names. **Warnings** say where
the code may not do what it seems or costs more than it seems.
**Information** (in RIDE51's Problems panel too) tells what an `imm`
parameter gains.

A warning, and the error `uninit`, has a name, at the end of its text:

```
main.z51:4:19: warning: a byte widened to a word (write (word)y to say so) [widen]
```

`#allow name, ...` turns those off on the next line only:

```
#allow widen
total = count                 // count is a byte, total a word: no warning here
```

| Name | Kind | When |
|------|------|------|
| `uninit` | error | A local read before it is written |
| `widen` | warning | A byte made a word without `(word)` |
| `short-list` | warning | An array given fewer values than its count |
| `local-init` | warning | A local array or struct with a value: written on every call |
| `missing-case` | warning | A `when` on an enum without some of its values and no `else` |
| `never-runs` | warning | Code that cannot run |
| `imm-slower` | warning | An `imm` parameter that makes the function slower |
| `imm-unread` | warning | An `imm` parameter never read |
| `contended` | warning | Self-modifying code in contended memory (4000h-7FFFh) |
| `redefine` | warning | A `#define` given again |

An unknown name is an error; an `#allow` that turns nothing off is a
warning. Syntax and type errors cannot be turned off.

## #assert

`#assert condition` stops the build when the condition, one the compiler
knows (sizes, offsets, constants), does not hold (C's `static_assert`):

```
#assert sizeof(Enemy) == 6                // the asm below reads (ix+5)
#assert len(TABLE) <= 256
```

```
main.z51:2:9: error: #assert failed: len(TABLE) <= 256
```

## Debug information, maps and dependencies

- `--debug FILE`: what RIDE51's debugger uses (lines, variables with
  their types, functions, each line's T-states). The IDE asks for it on
  every build.
- `--map FILE`: each symbol's address, kind, size, file and the
  functions it calls.
- `--asm FILE`: the assembly as the compiler wrote it, after its passes;
  useful to see what a construct costs.
- `--deps FILE`: a `make` rule with every file read (imports, includes,
  `embed`, `import asm`, the files given to commands).
