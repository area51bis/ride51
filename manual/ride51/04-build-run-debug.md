# Building, running and debugging

Part of the [RIDE51 manual](README.md).

## Building

The Build menu: **Build** (Ctrl+F9) builds the project in its active
configuration; **Rebuild** builds everything again; **Clean** removes
what was built; **Cancel build** stops it. Documents with changes are
saved first. Building, running and debugging need a project open.

What the tools print goes to the **Output** panel, colored; errors and
warnings, by file, to the **Problems** panel. Either one takes you to the
line, and Next problem and Previous problem go through them.

What each toolchain builds:

| Toolchain | Builds |
|-----------|--------|
| NASM | A `.COM` from one file, or objects linked by Open Watcom |
| Open Watcom | C and C++ for real mode (memory models tiny to huge) or 32-bit protected mode with DOS/4GW; its assembler and NASM's objects with them |
| DJGPP | C and C++ for 32-bit protected mode, with Allegro, JGMOD or MikMod if chosen |
| Z51 | A Spectrum, CPC, MSX or Master System program from Z51 sources (see the Z51 manual) |
| SjASMPlus | A Spectrum, CPC, MSX or Master System program from one assembler file and what it includes |
| z88dk | C (sccz80 or zsdcc) and z80asm assembler for the Spectrum, the CPC, the MSX or the Master System |
| cc65 | C (cc65) and ca65 assembler for the NES |
| asm6f | A NES program from one assembler file and what it includes |

Spectrum programs are built as a snapshot (`.sna`), a tape (`.tap`), a
TR-DOS disk (`.trd`, for the Pentagon) or a +3DOS disk (`.dsk`, for the
+3), as the project's output format says. A disk is made by RIDE51 of
the tape the toolchain builds: its files, its BASIC loader's loads made
the disk system's; the disk boots when the program runs (TR-DOS's
"boot", the +3's Loader). An assembler's source saves its code alone
for a disk when `RIDE51_DISK` is defined.

CPC programs are built as a tape (`.cdt`, which `RUN"` loads) or a
snapshot (`.sna`, the program in memory: the firmware is not set up in
it) with SjASMPlus, or as a disk (`.dsk`) with z88dk: RIDE51 puts the
program z88dk links on an AMSDOS disk, loaded and started at the start
address (1200h by default). Z51 makes any of the three. z88dk's new
library has no CPC version: CPC programs use the classic one.

MSX programs are built as a cartridge (`.rom`, which the BIOS starts as
the machine starts) with SjASMPlus or z88dk, or as a tape's binary
program (`.cas`) with z88dk (the classic library); Z51 makes both (its
cartridge copies the program to the RAM).

Master System programs are built as a cartridge (`.sms`) with SjASMPlus,
z88dk (either library) or Z51; with Z51, **Code location** says where its
code runs: in the cartridge's ROM (the default) or copied to the RAM
(about 8 KB at most).

NES programs are built as a cartridge (`.nes`, NROM with cc65: 32 KB of
program, 8 KB of tiles) with cc65 or asm6f; an asm6f source writes its
own iNES header. Each build copies the program and the resources into
`dist/`.

The output format is a setting of the build configuration too (Project
settings ▸ Build, a configuration, its Platform page): a project with a
`tape` configuration and a `disk` one makes a tape and a disk of the
same program, each with its build, both in `dist/` side by side; Run
runs the active configuration's.

## Running

**Run ▸ Run** (Shift+F10) builds and runs the program in its emulator:
dos51 for MS-DOS, zx51 for the Spectrum, cpc51 for the CPC (a tape's or
a disk's program starts at once), msx51 for the MSX (a cartridge in its
slot, a tape's program started at once), sms51 for the Master System
(the cartridge in its slot, without a BIOS), nes51 for the NES (the
cartridge in its slot). Its screen shows in the
**Screen** panel (or in the emulator's own window, by the run
configuration); with the panel focused, keys and the mouse go to the
program. Ctrl+Alt+G captures them so even the desktop's keys go to it;
Right Ctrl releases them.

Above the picture: the settings of the machine that matter
most (MS-DOS: CPU and clock; the Spectrum: model and ROMs; the CPC:
model and CRTC type; the MSX, the Master System and the NES: model), and the run
settings. The **Run** panel tells what happened: started, stopped, ended
with its exit code. **Stop** ends the program; **Run** (or **Debug**) while it
runs starts it again from a reset machine.

**Arguments...** sets the program's command line, and **Run ▸ Edit
configurations...** the run configurations (as Project settings ▸ Run).

## Debugging

**Run ▸ Debug** (Shift+F9) runs the program under the debugger. It
stops at breakpoints, or where **Pause** stops it; from a stop,
**Resume**, **Step into**, **Step over**, **Step out** and **Run to
cursor** go on. A step can also start debugging, stopped at the
program's start.

Debugging works at source level (lines, variables, types) for Z51, Open
Watcom, DJGPP, z88dk, NASM and SjASMPlus, at source lines and names for
cc65 and asm6f, and always at instruction level. A NES program stops
first at its reset vector.

### Breakpoints

| Kind | Stops when |
|------|------------|
| **Line** | The program reaches a source line. A click left of the line's number, or Toggle breakpoint (Ctrl+F8). It follows its line as you edit |
| **Address** | The program reaches an instruction, set in the Disassembly panel |
| **Data** | Memory is written, read, or either: a variable or an address and a size. Also *Break when value changes* on a variable |
| **I/O port** | The program reads or writes a range of ports |
| **Interrupt** | An interrupt is taken, or a software `INT` of a range of vectors runs |

Line breakpoints are set in the editor; the others with **Run ▸ New
breakpoint** (or, for data, from a variable). **Run ▸ Remove all
breakpoints** removes every one.

Any of them can have a **condition** (an expression such as
`lives == 0 && x > 100`) and a **hit count** (stop always, on the Nth
hit, from the Nth, every Nth), and a **log message** with expressions
in braces (`lives = {lives}, ship = {ship}`) written in the Run panel.
**Suspend** (checked by default) stops the program there; without it the
program goes on: the breakpoint writes its message, if it has one, and
counts its hits. In the gutter a breakpoint is red, yellow when it does
not suspend; one with a condition is a diamond (in the modern style, a
dot with a `?`). The right button on a breakpoint in the
gutter edits, disables or removes it. The **Breakpoints** panel lists them
all: a click goes to one; the right button enables, disables, edits or
removes it. They are kept with the project.

### Seeing the program

- **Variables**: the parameters, locals and globals of the frame chosen,
  with their types, opened as trees (structs, arrays, what a pointer
  points to). Values changed since the last stop are marked; any value
  can be changed.
- **Watches**: expressions evaluated at each stop. Expressions are C's:
  variables, members, indexes, pointers, casts, registers, arithmetic.
- **Call Stack**: the calls that led to the stop; choosing one shows its
  line and its variables.
- **Evaluate/Modify...**: evaluates an expression once, and changes what
  it names.
- Resting the pointer on a name in the editor shows its value.
- **CPU**: the registers and flags, those changed marked, each editable
  (with the 387's on MS-DOS).
- **Disassembly**: the instructions around the stop, with the program's
  names.
- **Memory**: bytes from an address or a symbol, also of the machine's
  other spaces (ports, the Spectrum 128's banks, the AY's registers).

The right button on a value (in Variables, Watches, Evaluate's result,
the editor's tooltip, or a register in CPU) opens its menu:

- **View as**: Default, Signed decimal, Unsigned decimal, Hexadecimal,
  Binary, Character or BCD; a struct's or an array's numbers follow it,
  and it is kept with the project. Each place has its own: a variable
  can show in hexadecimal in Watches and in decimal in Variables.
  **View as Array...** shows a
  pointer as that many elements.
- **Show in Memory View**: the Memory panel where the value is;
  **Follow in Memory**, **Follow in Disassembly** and **Jump to Source**:
  the address the value holds (a pointer, a word; not a byte).
- **Copy Value**, **Copy Name**, **Copy Address**; **Set value...**,
  **Add to Watches**, **Break when value changes**; **Expand All** and
  **Collapse All**.

**Set value** (F2; Enter or a double click on a value without parts)
edits the value in its place: its own row in Variables, Watches and
Evaluate's result, its value in CPU (there Enter or a double click on a
register, a part or a wider flag; a one-bit flag toggles). Enter sets
it, Esc leaves it as it was. It starts from the value as it shows (BCD
in hexadecimal, `42h`), and takes any expression: `42`, `-1`, `2Ah`,
`0x2A`, `101010b`, `0b101010`, `'A'`, `40 + 2`, `$sp - 2`. The tooltip's
values are set in a dialog.

Debug, Call Stack, Variables and Watches show when debugging starts; the
other panels are in Window ▸ Panels.

## Running the emulators alone

zx51, cpc51 and dos51 are programs of their own, with their own manuals: they
run games and programs without the IDE.

**Help ▸ About RIDE51** shows the versions of the IDE and of each
program, and the licence.
