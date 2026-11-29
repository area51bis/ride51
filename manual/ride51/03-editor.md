# The editor

Part of the [RIDE51 manual](README.md).

## Documents

Files open as tabs. Unsaved changes are marked, and RIDE51 asks before
closing them.

**Files changed by another program** are read again when you come back to
RIDE51 or show their tab (File ▸ Reload all from disk does it at once);
Undo brings back the text before. If you had changes there too, RIDE51 asks
which to keep, and it asks before saving over a file changed outside.

**Languages** with syntax colouring: C, C++, x86 assembly (NASM and MASM
syntax), Z80 assembly (SjASMPlus, z88dk), Z51, DOS batch, INI (and
`CONFIG.SYS`), JSON. The language comes from the file's name; File ▸
File properties ▸ Language chooses another.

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
- Indentation kept on Enter; Tab and Shift+Tab indent selected lines.
- **Extend selection** (Ctrl+W): the word, then the call, the string,
  the line, the whole function or block, what the brackets hold...;
  Ctrl+Shift+W goes back.
- Matching brace highlighted; line numbers, whitespace, indent guides and
  a right margin, each optional.

## Code assistance

For C, C++, Z51 and assembly, the editor understands the code as it is
written (in assembly: labels, local labels, constants, macros and
structures, and those of the files included):

- **Completion** while typing: variables, functions, a struct's members
  after `.` or `->`, keywords.
- **Parameter info**: the signature of the function being called, the
  current parameter marked.
- **Quick documentation**: resting the pointer on a name shows its
  declaration and its comment.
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
  body, then its prototype. On an `#include`, an `import` or an
  assembler's `include`, the file it brings in.
- **Go to file**, **Recent files** (Ctrl+E: the files you were in, the
  last one first), **Go to symbol** (any declaration of the project) and
  **File structure** (the current file's), filtered by typing.
- The **Structure** panel (Alt+7, Window ▸ Panels): the current file's
  declarations as a tree; Enter goes to one.
- **Go to line**; **Back** and **Forward** through the places jumped to.
- **Select in project view** and **Open containing folder**.

All of them are in the Search menu.
