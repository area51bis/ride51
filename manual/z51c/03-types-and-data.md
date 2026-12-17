# Types and data

Part of the [Z51 manual](README.md).

## Source text

One statement per line, no `;` (a `;` joins two statements on one line).
A line break ends a statement only where the statement could end;
anywhere else it is a blank, so braces, parameters, arguments and the
parts of a declaration go on any line:

```
fn add(a: byte, b: byte): byte
{
    if a == 0
    {
        return b
    }
    else
    {
        return a + b
    }
}
```

Where a statement could end, a line break ends it: an operator, a `(`
or a `[` at the start of the next line begins another statement (`*p = 1`,
`(q)[0] = 2`), and `return` alone on its line returns nothing. A long
expression is split after an operator. `import` and the `#` directives
are lines of their own.

```
// a comment
/* a block comment /* they nest */ */
/// a doc comment: shown by the editor for the declaration under it
```

A doc comment may show an image under its text with a line of its own,
as Doxygen's: `/// \image ship.png`. The PNG is looked for as a
command's input is: beside the source file, in the include folders, then
in the project's folder (`res/ship.png`); a path with spaces goes in quotes. `x,y,w,h` after it shows only
that part, a sprite in a sheet: `/// \image sheet.png 16,0,16,16`.

Numbers: `42`, `0x2A`, `$2A`, `2Ah`, `0b101010`, `101010b`, `1_000`; a
character `'A'` is its code. A number starts with a digit (`0FFh`, not
`FFh`).

## Types and conversions

| Type | What it is |
|------|------------|
| `byte`, `sbyte` | 8 bits, unsigned and signed: the natural type |
| `word`, `sword` | 16 bits, unsigned and signed |
| `bool` | `true` or `false`, one byte; conditions take only `bool` |
| `fix`, `sfix` | 8.8 fixed point: a byte of whole part and a byte of fraction |
| `*T` | A pointer to a `T` |
| `void` | No value (a function's result) |

There is no 32-bit type: [the library](07-library.md)'s BCD numbers count
past 65535.

**Arithmetic is done in the operands' type**: two bytes make a byte, with
no promotion to 16 bits, and it wraps (`250 + 10` is 4). A byte used
where a word is needed is a **warning** (`widen`) unless written as a
cast, so the cost is always seen:

```
var total: word
var count: byte
total = (word)count           // said: no warning
```

**Conversions are casts**, as in C: `(byte)w` (the low byte), `(sbyte)b`,
`(word)b`, `(fix)b`, `(Kind)b`, `(*Ship)addr`. A cast binds tighter than
any operator: `(byte)w >> 1` is `((byte)w) >> 1`.

**Parts** are functions, not casts: `hi(w)` and `lo(w)` (a word's bytes),
`word(h, l)` (a word from two bytes), `int(f)` and `frac(f)` (a fix's
parts).

`type Score = word` gives a type another name.

## Variables and constants

```
var score: word               // a global: 0 at the start
var lives: byte = 3
var count = 0                 // a bare number makes a byte
var ship = Ship { x: 120.0, y: 160 }   // the type from a typed value
var attrs: Attr[768] @ 0x5800 // at a fixed address
var buffer: byte[256] align 256
var _seen: byte               // '_': private to its file

const LIVES = 3               // no type: the type of where it is used
const SCREEN: *byte = 0x4000
const WAVE: byte[33] = { i => ((i >> 1) & 1) * 255 } align 64   // its data aligned
```

- `var x = 0` makes a **byte**; a number that does not fit in a byte
  (`var x = 300`, `var x = -1`) is an error that asks for the type
  (`var x: word = 300`).
- **Globals** are in the program's image: 0 unless given a value.
- `align n` (a power of two) starts a global's data at a multiple of n.
  The compiler fills the gap before it with the functions and data that
  fit, so little memory is lost.
- **Locals** (a `var` inside a function) hold no value until written.
  Reading one before it is written, on any path through the function, is
  an **error** (`uninit`). Locals are not on the stack: each has a fixed
  place, shared with the locals of functions that never run at the same
  time; byte and word locals live in registers where the code leaves one
  free.
- `const` values are computed by the compiler; they can use real numbers
  (`1.5`, `pi`, `sin`, `cos`, `sqrt`) while compiling, never at run time.
  With a variable, `sin`, `cos` and `sqrt` are computed at run time in
  fixed point ([Machine access](05-machine-access.md)).

## Arrays and structs

```
var rows: byte[24][32]
var first: byte[8] = [1, 2, 3]        // the first values (a warning: short-list)
var sevens: byte[100] = { 7 }         // every element 7
const SINE: sbyte[256] = { i => (sbyte)(127 * sin(i * 2 * pi / 256)) }
const MENU: *byte[] = ["PLAY\0", "QUIT\0"]   // [] counted from the values
const FONT: byte[768] = embed "font.bin"
```

- `[a, b, c]` lists the first elements; fewer than the count is a warning
  (`short-list`): a global's rest is 0.
- `{ v }` gives every element the value `v`; `{ i => ... }` gives element
  `i` the value the compiler computes for it.
- `embed "file"` puts a file's bytes there; `embed output "command"`
  what a command writes (below).
- `len(a)` is an array's count, `sizeof(T)` a type's size in bytes.
- There are no bounds checks.
- A local array or struct with a value is written on every call: a
  warning (`local-init`).

### Files through commands

```
const PIC: byte[] = embed output "myconv --mask ship.png"
const TAB: byte[] = embed output "pack data.txt" | "sort"
const SIN: byte[] = embed output "gen-sin 256"
#include output "levelgen levels.def {LEVELS}"   // its output read as Z51
```

- A word of a command that names a file or a folder is its input: it
  is looked for in the naming file's folder, the include folders, then
  the project's, and the command gets its whole path. The build depends
  on it, and the output is made again when it changes.
- The command's standard output is what is embedded or included.
  Several commands are chained with `|`, each reading the last one's
  output; the first reads nothing.
- In a command, `{machine}` is the machine (`zx48`, `cpc6128`…) and
  `{NAME}` a `#define`'s value (1 for one without). Words are split at
  spaces; `'a b'` is one word.
- The command is looked for in the project's `tools/`, then RIDE51's
  `tools/`, then the `PATH`, written without `.exe`. It runs in the
  project's folder.
- A command that fails is an error with its last line of errors; an
  error in an `#include`'s output is given at that `#include`.
- The outputs are kept in `.ride51/commands`, by the commands, the
  file's content and the commands' programs found in a `tools/` (their
  size and time): a command runs again only when one of them changes.
  The editor runs them too, as you write, without a build; a command
  that fails is a problem on its line.

```
struct Enemy {
    x: fix
    kind: Kind
    hp: byte
}
var boss = Enemy { x: 10.0, kind: Kind.skull, hp: 50 }   // missing fields are 0
var pack: Enemy[3] = [{ x: 1.0, hp: 9 }, { kind: Kind.bat }]   // the type from where it goes
```

A literal without its type's name, `{ field: value }`, takes the type of
where it goes: an array's element, a typed variable, the left side of an
`=`. A struct has no padding. There is no `=` between structs and no struct
passed or returned by value: `copy(&a, &b, sizeof(Enemy))` copies one,
and functions take a pointer.

### enum

```
enum Kind { bat, ghost, skull = 5 }
var k = Kind.bat
if k == ghost { ... }         // the type known: the name alone
```

An enum is a byte.

### bits

```
bits Attr { ink: 3, paper: 3, bright: 1, flash: 1 }   // from bit 0 upward
var a = Attr { ink: 7, paper: 1 }
a.bright = true               // a 1-bit field is a bool: SET, RES, BIT
```

A `bits` type is a byte (or a word) with named fields, each with its
width; reading or writing a field is the shifts and masks you would
write.

### Pointers

`&x` is `x`'s address, `*p` what `p` points at, `p[i]` the `i`th element
from `p`, `p->f` a field through a pointer (`.` on a pointer is an
error), `null` no address. `p + n` moves `n` elements, not bytes.

A pointer takes 2 bytes. On the SNES, `--pointers far` makes it 3: the
address and its bank, so a bank's code can point at any bank's data and
pass it to bank 0's functions (`FAR_POINTERS` is defined). A pointer to a
function stays 2 bytes; `p + n` does not cross a bank; `(word)p` is the
address without the bank.

A pointer to a function is written in parentheses:

```
var actions: *(fn(byte): bool)[3] = [jump, fire, pause]
```

## Strings

A string is **exactly its bytes**: nothing is added at its end.
`"HELLO\0"` ends in a 0 because the 0 is written; the library's
functions that print take a count or stop at that 0.

- Escapes: `\n`, `\t`, `\0`, `\"`, `\'`, `\\`, `\xNN`.
- Strings with the same bytes are one copy in memory (they are read-only).
- Spectrum characters: `©` and `£` are its codes.
- Constants inside a string: `"\{INK, 2}HELLO"` puts the bytes of
  `INK` and `2` there (a word takes two, the low byte first); names of
  constants, numbers and characters, separated by commas.
