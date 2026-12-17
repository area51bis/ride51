# The editor

Part of the [RIDE51 manual](README.md).

## Documents

Files open as tabs. Unsaved changes are marked, and RIDE51 asks before
closing them.

**Files changed by another program** are read again when you come back to
RIDE51 or show their tab (File ▸ Reload all from disk does it at once);
Undo brings back the text before. If you had changes there too, RIDE51 asks
which to keep, and it asks before saving over a file changed outside.

**Languages** with syntax coloring: C, C++, x86 assembly (NASM and MASM
syntax), Z80 assembly (SjASMPlus, z88dk), 6502 assembly (asm6f, ca65, MADS),
Z51, DOS batch, INI (and `CONFIG.SYS`), JSON. The language comes from the
file's name; an assembler's file (`.asm`, `.inc`, `.s`) is in the
assembly of the project's machine (of its active target). File ▸ File
properties ▸ Language chooses another.

**Encodings and line endings**: UTF-8, the DOS code pages 437 and 850,
ISO-8859-1 and -15, and Windows-1252; a file that is not UTF-8 is asked about
when it opens, and can be reloaded or converted later. Line endings (LF,
CRLF, CR) are kept as the file has them and can be changed. Both are in
File ▸ File properties.

## Editing

- Undo and redo, cut, copy and paste.
- Duplicate, delete and move lines.
- **Multiple carets**: add one above or below, add the next occurrence of
  the selection, or select all of them, and type in every place at once.
- Indentation kept on Enter; Tab and Shift+Tab go to the next or the
  previous indent level (the selected lines, or the cursor's line).
- Home goes to the line's first character past its indent, then to the
  column 0, and back.
- **Extend selection** (Ctrl+W): the word, then the call, the string,
  the line, the whole function or block, what the brackets hold, a
  `#if` branch, the whole `#if` ... `#endif`...;
  Ctrl+Shift+W goes back.
- Matching brace highlighted; line numbers, whitespace, indent guides and
  a right margin, each optional.
- **Code folding**: blocks (braces, comments of several lines, `#if` ...
  `#endif`, an assembler's macros, conditionals, procedures and
  structures) fold with a click on the marker left of the text, or with
  Edit ▸ Folding (Ctrl++ and Ctrl+-; with Shift, every block). A folded
  block shows `...`; the cursor skips it, and it opens when the cursor
  goes into it.
- **Inline expansions** (Z51): the marker beside an `#include` or a text
  `embed` opens what it puts in (the file, or its commands' output) under
  the line, on another background and read-only; the marker or Collapse
  closes it. The errors in an included file are marked on its `#include`
  and on their lines when it is open; Ctrl+click on a name the file
  declares opens it at that name, marked until you move the cursor.

## Code assistance

For C, C++, Z51 and assembly, the editor understands the code as it is
written (in assembly: labels, local labels, constants, macros and
structures, and those of the files included):

- **Completion** while typing: variables, functions, a struct's members
  after `.` or `->`, keywords.
- **Parameter info**: the signature of the function being called, the
  current parameter marked.
- **Quick documentation**: resting the pointer on a name shows its
  declaration and its comment, with the comment's image under it (Z51:
  `/// \image ship.png`; imgconv's sprites show theirs).
- **Errors as you type** (Z51): the compiler's errors and warnings
  underlined, their message on the pointer.
- **T-states** (Z51): each line's cycle count beside its number; the
  pointer on it says what it means. The right button on the gutter shows
  or hides the line numbers and the T-states (also in Settings ▸ Editor).

## Finding and navigating

- **Find and replace** in the document (a bar above it): case, whole
  words, regular expressions.
- **Find in files** and **Replace in files**: in the project or a folder,
  the results in the Find panel.
- **Go to declaration** (Ctrl+B, or Ctrl+click on a name): a function's
  body, then its prototype; in assembly, a label of another source of the
  project too. On an `#include`, an `import` or an assembler's `include`,
  the file it brings in.
- **Go to file**, **Recent files** (Ctrl+E: the files you were in, the
  last one first), **Go to symbol** (any declaration of the project) and
  **File structure** (the current file's), filtered by typing.
- The **Structure** panel (Alt+7, Window ▸ Panels): the current file's
  declarations as a tree; Enter goes to one.
- **Go to line**; **Back** and **Forward** through the places jumped to.
- **Select in project view** and **Open containing folder**.

All of them are in the Search menu.

## Help

The **Help** panel is a reference at hand, as Borland C++'s help was:

- **F1** (Help ▸ Topic search) on a word shows its topic: a C keyword or
  a function of the C library (with which toolchains have it) or of
  Open Watcom's or DJGPP's DOS headers (the compiler's own), of Allegro or
  of z88dk's library, a keyword,
  type, built-in function or directive of Z51 (`while`, `fix`, `#if`),
  a name of the Z51 library (the one of the machine the program is for),
  a Z80 instruction (its forms with their bytes, T-states and flags), an
  x86 one (its forms, opcodes and the 386's and 486's cycles) or a 68000
  one (its forms, modes, sizes, cycles and flags), a
  directive of SjASMPlus, z80asm, NASM, wasm or GNU as (the assembler that builds
  the file), an interrupt of DOS or the BIOS (`int 21h`, `0x10`), or the
  hardware: a port, a system variable or a ROM routine of the Spectrum,
  the CPC or the PC (`0FEh`, `#7F00`, `0x3DA`, `5C78h`, `rst 10h`), or an operator (`<<=`, `!=`, `->`). With a tooltip
  shown, F1 gives the help of what the tooltip shows. A word without a
  topic opens the Index at it.
- Resting the pointer on such a word (or Ctrl+Q) shows a summary of its
  topic, and Parameter info (Ctrl+P) its parameters.
- **Help ▸ Index** (Shift+F1): every topic, found by typing part of its
  name.
- **Help ▸ Contents**: the books by subject (Z51; Z80 assembly; 6502
  assembly; 65816 assembly; C; 68000 assembly; x86 assembly; MS-DOS; SM83
  assembly; ZX Spectrum; ZX81 and ZX80; Amstrad CPC; MSX; Master System;
  NES; Game Boy; Commodore 64; Atari 8-bit; SNES; Mega Drive), each with
  its sections and topics.
- A topic shows its syntax, what it does, its parameters, what it gives,
  where it exists, an example and other topics to see. **Tab** chooses a
  link, **Enter** or a click follows it, **Backspace** goes back; *Copy*
  puts the example on the clipboard.

With Borland's keymap the keys are Borland's: F1 Contents, Ctrl+F1 Topic
search, Shift+F1 Index, Alt+F1 Previous topic.
