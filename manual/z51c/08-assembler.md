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
| `device`, `page`, `slot` | Spectrum memory, 6128 banks, the Sega mapper's, an MSX MegaROM's, the MSX2's mapper (below) |
| `around from, to, size` | `size` bytes from here would cross `from` (or here is between `from` and `to`): they go on at `to` (Z51's: its parts round a bank's window) |
| `savesna`, `savebin` | The program's files |
| `cpu z80`, `6502`, `65816`, `spc700`, `sm83` | The instructions that follow (below) |
| `a8`, `a16`, `i8`, `i16` | The 65816's immediates' widths from here on |
| `disp addr` ... `ent` | What is between assembled for `addr` (its labels, `$`, branches), its bytes where it is: code another CPU runs from its own memory |
| `end` | The end of the source |

Not supported: macros, `MODULE`, `STRUCT`, Lua.

## Other CPUs

- `cpu 6502`: the NES's and the C64's; `lda #1`, `sta 20h,x`, `lda (40h),y`;
  an address under 100h is the zero page's (`a:` asks for the absolute).
- `cpu 65816`: the SNES's, in ca65's syntax: the direct page, absolute or
  long by the value, or `z:`, `a:`, `f:`; `#<`, `#>`, `#^`; `[10h],y`,
  `3,s`, `mvn #7Eh,#7Fh`; the immediates' widths by `a8`...`i16` and by
  `rep` and `sep` with a known value.
- `cpu spc700`: the SNES's sound CPU, in Sony's syntax: `mov a,#1`,
  `mov a,20h+x`, `mov a,[20h]+y`, `mov (x)+,a`, `set1 20h.3`,
  `and1 c,/1234h.5`, `mov 12h,#34h`; an address under 100h is the direct
  page's (`!` asks for the absolute: `mov a,!20h`).
- `cpu sm83`: the Game Boy's, in RGBDS's syntax or with the Z80's
  parentheses: `ld a,[hl+]` or `ld a,(hl+)` (`[hli]`, `ldi`, `ldd` too),
  `ldh [0FF40h],a` (its address whole), `ldh a,[c]`, `ld hl,sp+5`,
  `add sp,-2`; `stop` is two bytes (10h 00h), as RGBDS writes it.

## DEVICE and the Spectrum's memory at the start

`device ZXSPECTRUM48` or `device ZXSPECTRUM128` gives the assembly the
Spectrum's memory: `org` puts bytes in it, and in the 128K `slot 3` and
`page N` choose the bank at C000h. `savesna "name.sna", start` writes a
snapshot that starts at `start`; `savebin "name.bin", addr, len` writes
bytes.

`device AMSTRADCPC6128` gives the CPC's 64K, empty, and its extra banks:
`page 4` to `page 7` puts what follows in that bank at 4000h-7FFFh
(`slot 1`), `page 1` back in the memory's own.

`device SEGAMAPPER` gives a Master System's or Game Gear's cartridge:
0000h-7FFFh its banks 0 and 1, and `page 2` to `page 63` puts what follows
in that bank at 8000h-BFFFh (`slot 2`).

`device MSXASCII16` gives an MSX MegaROM's banks: `page 2` to `page 63` puts
what follows in that bank at 4000h-7FFFh (`slot 1`), `page 0` back in the
memory's own. `device MSXMAPPER` gives the MSX2's memory mapper: `page 4` to
`page 7` puts what follows in that segment at 4000h-7FFFh (`slot 1`), `page
2` back in the memory's own.

A snapshot starts with the Spectrum as BASIC leaves it when `RANDOMIZE
USR` enters a program (the 48K ROM's system variables, BASIC's stack,
interrupts on in IM 1), so the program can use the ROM's routines and
return to BASIC with `ret`.

`z51c` writes the program's files itself; these directives are for
assembly written to make its own (an `import asm` file needs none of
them).
