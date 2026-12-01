# The assembler

Part of the [Z51 manual](README.md).

z51c has its own Z80 assembler, for `asm { }` blocks, `asm fn` and the
files of `import asm`. It reads SjASMPlus's syntax, as far as a program
needs it, and writes the same bytes (checked instruction by instruction
against SjASMPlus).

## Syntax

A file of `import asm`:

```
; a comment
COUNT equ 32            ; a value (also COUNT = 32)
clear_attrs:            ; a label
    ld hl, 0x5800
    ld b, COUNT
.loop:                  ; a local label (of the last label without a dot)
    ld (hl), %00111000
    inc hl
    djnz .loop
    ret
```

- Every Z80 instruction, the undocumented ones too (`sll`, `ixh`, `ixl`,
  `out (c),0`).
- Numbers: `42`, `0x2A`, `$2A`, `2Ah`, `0b101010`, `101010b`, `%101010`;
  characters `'A'`; `$` is the current address.
- Expressions with `+ - * / % & | ^ << >> ~` and parentheses.
- In an `asm` block or an `asm fn`, the program's variables, constants
  and functions are names the assembly can use, and every label is
  already local to its function: it is written without the dot.

## Directives

| Directive | What it does |
|-----------|--------------|
| `org addr` | Where the next bytes go |
| `db`, `defb`, `byte`, `dm`, `defm` | Bytes and strings |
| `dz` | A string with a 0 after it |
| `dc` | A string with bit 7 set in its last character |
| `dw`, `defw`, `word` | Words, low byte first |
| `ds`, `defs`, `block n [, v]` | `n` bytes of `v` (0) |
| `align n [, v]` | Up to the next multiple of `n` |
| `equ`, `=` | A label's value |
| `include "file"` | A file's text |
| `incbin "file" [, offset [, count]]` | A file's bytes |
| `assert expr` | An error if `expr` is 0 |
| `if`, `ifdef`, `ifndef`, `else`, `endif` | Conditions |
| `device`, `page`, `slot` | The Spectrum's memory, the 6128's banks (below) |
| `around from, to, size` | `size` bytes from here would cross `from` (or here is between `from` and `to`): they go on at `to` (Z51's: its parts round a bank's window) |
| `savesna`, `savebin` | The program's files |
| `end` | The end of the source |

Not supported: macros, `MODULE`, `STRUCT`, Lua.

## DEVICE and the Spectrum's memory at the start

`device ZXSPECTRUM48` or `device ZXSPECTRUM128` gives the assembly the
Spectrum's memory: `org` puts bytes in it, and in the 128K `slot 3` and
`page N` choose the bank at C000h. `savesna "name.sna", start` writes a
snapshot that starts at `start`; `savebin "name.bin", addr, len` writes
bytes.

`device AMSTRADCPC6128` gives the CPC's 64K, empty, and its extra banks:
`page 4` to `page 7` puts what follows in that bank at 4000h-7FFFh
(`slot 1`), `page 1` back in the memory's own.

A snapshot starts with the Spectrum as BASIC leaves it when `RANDOMIZE
USR` enters a program (the 48K ROM's system variables, BASIC's stack,
interrupts on in IM 1), so the program can use the ROM's routines and
return to BASIC with `ret`.

`z51c` writes the program's files itself; these directives are for
assembly written to make its own (an `import asm` file needs none of
them).
