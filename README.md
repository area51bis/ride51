# RIDE51

A retro development environment for **MS-DOS** and the classic 8 and
16-bit computers and consoles: an IDE, eleven emulators and a compiler,
made to work together. Write a program, build it with the compilers of
its platform and debug it line by line inside the emulator.

![RIDE51 debugging a C program for MS-DOS (DJGPP) in ride-dos, stopped at a breakpoint](manual/images/ride51-dos-modern-dark.png)

*Debugging a C program for MS-DOS (DJGPP), stopped at a breakpoint in the
middle of the fire: the source, the emulator's screen, the call stack,
the variables and the CPU, side by side. Below, a C program for the ZX
Spectrum (z88dk) in the retro style:*

![RIDE51 in the retro style debugging a C program for the ZX Spectrum (z88dk)](manual/images/ride51-zx-retro-borland.png)

| Program | What it is | Manual |
|---------|------------|--------|
| `ride51` | The IDE: projects, an editor that understands the code, building with the toolchains of each platform, running and debugging in the emulators | [RIDE51 manual](manual/ride51/README.md) |
| `ride-dos` | MS-DOS PC: a 386/486 with SVGA and Sound Blaster, and a DOS of its own | [ride-dos manual](manual/ride-dos/README.md) |
| `ride-zx` | ZX Spectrum (48K to Pentagon), ZX81 and ZX80 | [ride-zx manual](manual/ride-zx/README.md) |
| `ride-cpc` | Amstrad CPC 464 and 6128 | [ride-cpc manual](manual/ride-cpc/README.md) |
| `ride-msx` | MSX1 and MSX2 | [ride-msx manual](manual/ride-msx/README.md) |
| `ride-sms` | Master System, Game Gear, SG-1000, SC-3000 and ColecoVision | [ride-sms manual](manual/ride-sms/README.md) |
| `ride-nes` | NES and Famicom | [ride-nes manual](manual/ride-nes/README.md) |
| `ride-snes` | Super Nintendo, with its coprocessors | [ride-snes manual](manual/ride-snes/README.md) |
| `ride-md` | Mega Drive and Genesis | [ride-md manual](manual/ride-md/README.md) |
| `ride-gb` | Game Boy, Pocket and Color | [ride-gb manual](manual/ride-gb/README.md) |
| `ride-c64` | Commodore 64 | [ride-c64 manual](manual/ride-c64/README.md) |
| `ride-atari` | Atari 8-bit computers | [ride-atari manual](manual/ride-atari/README.md) |
| `z51c` | Z51, a programming language made for 8-bit machines, and its compiler | [Z51 manual](manual/z51c/README.md) |
| `imgconv` | Turns PNG images into each machine's sprites, tiles and palettes | [imgconv manual](manual/imgconv/README.md) |

Every emulator also works on its own, for any program or game.

## Why

Writing a program for these machines today means putting together an
editor, a cross compiler, an emulator and, with luck, a debugger, each
from somewhere else and none of them aware of the others: the build
leaves a file, the emulator loads it, and when something goes wrong you
are back to guessing, or to reading registers in a monitor with no idea
of which line of your source you are on.

RIDE51 was born to make that one tool, with the comfort of a modern IDE
and the look of the ones of the time.

## What makes it different

- **One piece.** The IDE, the emulators and the compiler are written
  together, from scratch, in C (and a small subset of C++ for the
  interface), with no third-party libraries and no external emulators.
  The emulators speak a debugging protocol of their own to the IDE.
- **Source-level debugging inside the emulator**, with the real
  compilers and assemblers of each platform, installed from the IDE.
  Breakpoints on lines, addresses, data reads and writes, I/O ports and
  interrupts, with conditions the emulator checks as it runs; variables
  and watches with their types; the call stack, the registers, the
  memory.
- **Exact emulators.** Timing is emulated where programs depend on it:
  contended memory, the floating bus, the picture drawn as the machine
  draws it. ride-dos runs real-mode and protected-mode programs
  (DOS/4GW, DJGPP, PMODE/W) on its own DOS: no MS-DOS needed.
- **A modern editor in a retro look.** Completion, parameter info, go to
  declaration or symbol, find in files, code folding, multiple carets,
  for C, C++, assembly and Z51; in a text-mode style like the IDEs of the
  early nineties, or a modern one.
- **A monitor of your choice.** CRT, LCD, pixel perfect or your own
  shader, in any emulator.
- **The tools come to you.** Tools ▸ Platforms and tools downloads and
  installs each compiler, verified, with its licence shown first.
- **Portable.** One folder: RIDE51 writes nothing outside it.

### Z51

Z51 is a language designed for 8-bit processors rather than a general one
carried to them:

- **No hidden cost.** Every construct has one good translation to machine
  code; `byte` is the natural type, arithmetic is not promoted to 16 bits,
  and a pointer is visible where it is used.
- **The machine within reach.** Parameters in the registers you choose
  (`a: byte in A`, a result in the carry), `mem[addr]`, `interrupt fn`,
  inline assembly and `asm fn`, parameters that live in the instructions
  themselves (self-modifying code, `imm`), with the compiler telling
  whether they pay.
- **Costs in sight.** The editor shows each line's T-states as you write,
  and the compiler's errors and warnings as you type.
- **A full toolchain.** Its own assembler, optimizer, debug information
  for RIDE51's debugger, and a library whose common layer lets one
  program be built for many machines.

## Getting it

Download the release for your system from the releases page, check it
against its `.sha256`, and unpack it anywhere:

- **Windows 10 or later (x64)**: `ride51-<version>-windows-x64.zip`; run
  `ride51.exe`.
- **Linux x64**: `ride51-<version>-linux-x64.tar.xz`; run `ride51`.
- **macOS 10.13 or later (Intel)**: `ride51-<version>-macos-x64.tar.gz`;
  **macOS 11 or later (Apple silicon)**: `ride51-<version>-macos-arm64.tar.gz`.
  The programs are not signed: once, in Terminal, run
  `xattr -dr com.apple.quarantine` on the folder; then run `ride51`.

Then open one of the [examples](examples/README.md); the
[RIDE51 manual](manual/ride51/01-getting-started.md) has the first steps.

To build from the source instead: on Windows 10 or later (x64), with Visual
Studio's Build Tools and their "Desktop development with C++", run
`build.bat --config=release`; the programs are in `build\msvc-release\bin`.
On Linux, `./build.sh --config=release` (GCC or clang, the X11 headers);
on macOS, `./build.sh --cc=clang --config=release` (Xcode's command line
tools).

## Licence

RIDE51 is under the MIT licence ([LICENSE](LICENSE)). It ships the ZX
Spectrum and Amstrad CPC ROMs by Amstrad's permission, C-BIOS for MSX and
AltirraOS for Atari, and
installs tools that keep their own licences: see [THIRD-PARTY.md](THIRD-PARTY.md).
