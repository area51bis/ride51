# RIDE51

A retro development environment for **MS-DOS**, the **ZX Spectrum**,
the **Amstrad CPC**, the **MSX**, the **Master System** and the **NES**: an
IDE, six emulators and a compiler, made to work together.

![RIDE51 debugging a C program for MS-DOS (DJGPP) in dos51, stopped at a breakpoint](manual/images/ride51-dos-modern-dark.png)

*Debugging a C program for MS-DOS (DJGPP), stopped at a breakpoint in the
middle of the fire: the source, the emulator's screen, the call stack,
the variables and the CPU, side by side. Below, a C program for the ZX
Spectrum (z88dk) in the retro style:*

![RIDE51 in the retro style debugging a C program for the ZX Spectrum (z88dk)](manual/images/ride51-zx-retro-borland.png)

| Program | What it is | Manual |
|---------|------------|--------|
| `ride51` | The IDE: projects, an editor that understands the code, building with the toolchains of each platform, running and debugging in the emulators | [RIDE51 manual](manual/ride51/README.md) |
| `zx51` | ZX Spectrum emulator: 48K, 128K, +2, +2A, +3, Pentagon, Inves | [zx51 manual](manual/zx51/README.md) |
| `cpc51` | Amstrad CPC emulator: 464 and 6128, the five CRTC types | [cpc51 manual](manual/cpc51/README.md) |
| `msx51` | MSX emulator: MSX1 and MSX2, C-BIOS included, cartridges, tapes and disks | [msx51 manual](manual/msx51/README.md) |
| `sms51` | Sega Master System emulator: cartridges and cards, the pads | [sms51 manual](manual/sms51/README.md) |
| `nes51` | NES and Famicom emulator: NTSC, PAL, Famicom and Dendy, the common mappers, the Famicom Disk System | [nes51 manual](manual/nes51/README.md) |
| `dos51` | MS-DOS PC emulator: a 386/486 with SVGA and Sound Blaster, and a DOS of its own | [dos51 manual](manual/dos51/README.md) |
| `z51c` | Z51, a programming language made for the Z80, and its compiler | [Z51 manual](manual/z51c/README.md) |
| `imgconv` | Turns PNG images into a machine's sprites, tiles and palettes, for Z51 programs | [imgconv manual](manual/imgconv/README.md) |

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
  compilers of the time: Open Watcom (real mode and DOS/4GW), DJGPP,
  NASM, SjASMPlus, z88dk and Z51. Breakpoints on lines, addresses, data
  reads and writes, I/O ports and interrupts, with conditions the
  emulator checks as it runs; variables and watches with their types; the
  call stack, the registers, the memory.
- **Exact emulators.** zx51 is exact to the T-state (contended memory,
  the floating bus, the picture drawn line by line); cpc51 too (the Gate
  Array's waits, the picture drawn a microsecond at a time, each of the
  five CRTC types as it behaves). dos51 runs real-mode
  and protected-mode programs (DOS/4GW, DJGPP, PMODE/W) on its own DOS:
  no MS-DOS needed.
- **A modern editor in a retro look.** Completion, parameter info, go to
  declaration or symbol, find in files, multiple carets, for C, C++ and
  Z51; in a text-mode style like the IDEs of the early nineties, or a
  modern one.
- **The tools come to you.** Tools ▸ Platforms and tools downloads and
  installs each compiler, verified, with its licence shown first.
- **Portable.** One folder: RIDE51 writes nothing outside it.

### Z51

Z51 is a language designed for the Z80 rather than a general one carried
to it:

- **No hidden cost.** Every construct has one good translation to Z80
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
  for RIDE51's debugger, and its library for the Spectrum, the CPC, the
  MSX and the Master System, each program built for any of them.

## Getting it

Download the release for your system from the releases page, check it
against its `.sha256`, and unpack it anywhere:

- **Windows 10 or later (x64)**: `ride51-<version>-windows-x64.zip`; run
  `ride51.exe`.
- **Linux x64**: `ride51-<version>-linux-x64.tar.xz`; run `ride51`.
- **macOS 10.13 or later (Intel)**: `ride51-<version>-macos-x64.tar.xz`;
  **macOS 11 or later (Apple silicon)**: `ride51-<version>-macos-arm64.tar.xz`.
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
Spectrum's and the Amstrad CPC's ROMs by Amstrad's permission and C-BIOS for the MSX, and
installs tools that keep their own licences: see [THIRD-PARTY.md](THIRD-PARTY.md).
