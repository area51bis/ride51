# The z51 compiler

Part of the [Z51 manual](README.md).

## Command line

```
z51c [options] FILE.z51
```

| Option | What it does |
|--------|--------------|
| `-o FILE` | The program, by the name's extension: `.sna` (the default), `.tap` or `.bin`; on the CPC `.sna` (the default), `.cdt`, `.dsk` or `.bin`; on the MSX `.rom` (the default), `.cas` or `.bin`; on the Master System `.sms` |
| `--machine zx48\|zx128\|cpc464\|cpc6128\|msx1\|msx2\|sms` | The machine (default `zx48`) |
| `-O balanced\|speed\|size` | The optimization mode (default `balanced`) |
| `-D NAME[=N]` | A `#define`, as if written in the source |
| `-I DIR` | Also look there for `import` and `#include` |
| `--org ADDR` | Where the program starts (default `0x8000`; on the CPC `0x1000`; on the Master System `0x69` with the code in the ROM, else `0xC000`) |
| `--code rom\|ram` | The Master System's: the code in the cartridge's ROM (the default) or copied to the RAM |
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
and RIDE51 jump to them. The exit status is 0 when the program was made.

In RIDE51 the project's build settings set the same options (machine,
mode, defines, include folders, origin), and the editor uses the compiler
itself while you type: the editor and the build never disagree.

## Machines: the Spectrum, the Amstrad CPC, the MSX and the Master System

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
  256), clears the VRAM, sets both palettes to the TMS9918's 16 colors,
  turns the display and its interrupt on; the interrupt reads the VDP's
  status (`halt()` waits a frame), the pause button sets a flag the
  library reads.
- The defines `ZX`, `CPC`, `MSX` or `MASTER_SYSTEM`, and the machine's name in capitals
  (`ZX48`, `CPC6128`, `MSX1`, `SMS`...), tell a program which machine it is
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

## Outputs: .sna, .tap, .bin; .cdt, .dsk; .rom, .cas; .sms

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
- **.cas** (MSX): a tape with the program as one binary file, which
  `BLOAD"CAS:",R` loads and starts (msx51 starts it at once, even on
  C-BIOS, which has no BASIC).
- **.sms** (Master System): a 32 KB cartridge with the header (`TMR
  SEGA`, its checksum) an export BIOS checks. Paging (the Sega mapper)
  is not made yet.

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
