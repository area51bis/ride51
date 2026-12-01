# Building, running and debugging

Part of the [RIDE51 manual](README.md).

## Building

The Build menu: **Build** (Ctrl+F9) builds the project in its active
configuration, or the current file when no project is open; **Rebuild**
builds everything again; **Clean** removes what was built; **Cancel
build** stops it. Documents with changes are saved first.

What the tools print goes to the **Output** panel, coloured; errors and
warnings, by file, to the **Problems** panel. Either one takes you to the
line, and Next problem and Previous problem go through them.

What each toolchain builds:

| Toolchain | Builds |
|-----------|--------|
| NASM | A `.COM` from one file, or objects linked by Open Watcom |
| Open Watcom | C and C++ for real mode (memory models tiny to huge) or 32-bit protected mode with DOS/4GW; its assembler and NASM's objects with them |
| DJGPP | C and C++ for 32-bit protected mode, with Allegro, JGMOD or MikMod if chosen |
| Z51 | A Spectrum program from Z51 sources (see the Z51 manual) |
| SjASMPlus | A Spectrum or CPC program from one assembler file and what it includes |
| z88dk | C (sccz80 or zsdcc) and z80asm assembler for the Spectrum or the CPC |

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
library has no CPC version: CPC programs use the classic one. Each build
copies the program and the resources into `dist/`.

The output format is a setting of the build configuration too (Project
settings ▸ Build, a configuration, its Platform page): a project with a
`tape` configuration and a `disk` one makes a tape and a disk of the
same program, each with its build, both in `dist/` side by side; Run
runs the active configuration's.

## Running

**Run ▸ Run** (Shift+F10) builds and runs the program in its emulator:
dos51 for MS-DOS, zx51 for the Spectrum, cpc51 for the CPC (a tape's or
a disk's program starts at once). Its screen shows in the
**Screen** panel (or in the emulator's own window, by the run
configuration); with the panel focused, keys and the mouse go to the
program. Ctrl+Alt+G captures them so even the desktop's keys go to it;
Right Ctrl releases them.

Above the picture: **Rerun**, the settings of the machine that matter
most (MS-DOS: CPU and clock; the Spectrum: model and ROMs; the CPC:
model and CRTC type), and the run
settings. The **Run** panel tells what happened: started, stopped, ended
with its exit code. **Stop** ends the program; **Rerun** starts it again
from a reset machine.

**Arguments...** sets the program's command line, and **Run ▸ Edit
configurations...** the run configurations (as Project settings ▸ Run).

## Debugging

**Run ▸ Debug** (Shift+F9) runs the program under the debugger. It
stops at breakpoints, or where **Pause** stops it; from a stop,
**Resume**, **Step into**, **Step over**, **Step out** and **Run to
cursor** go on. A step can also start debugging, stopped at the
program's start.

Debugging works at source level (lines, variables, types) for Z51, Open
Watcom, DJGPP, z88dk, NASM and SjASMPlus, and always at instruction
level.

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
hit, from the Nth, every Nth). The right button on a breakpoint in the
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

Debug, Call Stack, Variables and Watches show when debugging starts; the
other panels are in Window ▸ Panels.

## Running the emulators alone

zx51, cpc51 and dos51 are programs of their own, with their own manuals: they
run games and programs without the IDE.

**Help ▸ About RIDE51** shows the versions of the IDE and of each
program, and the licence.
