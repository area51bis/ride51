# Machine access

Part of the [Z51 manual](README.md).

## Memory and ports

```
mem[0x5800] = 0x38            // a byte at an address
mem[addr] |= 0x80             // one SET
var w = memw[0x5C78]          // a word (low byte first)
var k = in(0xFEFE)            // a port: 16 bits, as IN A,(C) with BC
out(0xFE, 2)
var ship: Ship @ 0x8000       // a variable at a fixed address
```

Built-in functions for the machine:

| Function | What it does |
|----------|--------------|
| `in(port)`, `out(port, v)` | Read or write a port |
| `halt()` | Wait for the next interrupt |
| `di()`, `ei()` | Interrupts off and on |
| `copy(to, from, n)` | Copy `n` bytes |
| `fill(to, v, n)` | Fill `n` bytes with `v` |
| `clear(a, v)` | Every element of the array `a` set to `v` |
| `rol(x)`, `ror(x)` | Rotate a byte one bit |
| `swap(x)` | A byte's two halves exchanged |
| `min(a, b)`, `max(a, b)` | The smaller, the larger |
| `abs(x)` | A signed number without its sign, in its unsigned type: `sbyte` gives a `byte`, `sword` a `word`, `sfix` a `fix` (`abs(-128)` is 128) |
| `sin(x)`, `cos(x)` | Of an `sfix` in radians, an `sfix` (-1.0 to 1.0, within 2/256): a table of a quarter turn (130 bytes) and a straight line between two of its values; about 1 650 T-states |
| `sqrt(x)` | Of a `fix`, a `fix`: the largest whose square is `x` or less; about 2 650 T-states |

With numbers the compiler knows, `sin`, `cos`, `sqrt` and `abs` are
computed while compiling, as real numbers (`const S = sin(pi / 6)`). For
integers, the library's **math** has `int_sin`, `int_cos` and `int_sqrt`
([The library](07-library.md)).
| `len(a)`, `sizeof(T)`, `offset(T, f)` | An array's count, a type's size, a field's offset |

## Interrupts

```
var ticks: byte

interrupt fn frame() {
    ticks += 1
}

fn main() {
    loop {
        halt()                // waits for frame() to run
        ...
    }
}
```

With an `interrupt fn` the program sets IM 2 at its start, with the table
it needs, and the function runs at every frame (50 times a second); it
saves and restores every register it may change. Without one, the ROM's
interrupt (IM 1) runs, which is what the [library](07-library.md)'s
`rom` module needs.

On the CPC the program's own handler runs in IM 1 (the ROMs are out):
the CPC interrupts six times a frame, and the `interrupt fn` runs on the
frame's first (at the VSYNC), 50 times a second; `halt()` waits for that
one, not for the next of the six. The other five only return.

On the MSX the `interrupt fn` runs in IM 2 at each frame of the VDP (60
times a second, 50 on a European MSX: `get_frame_rate()`), and reads the
VDP's status first, which the interrupt needs. Without one, the BIOS's
interrupt (IM 1) runs. The library's drawing routines may not be called
from it.

## Inline assembly

An `asm { }` block goes among the statements; it uses the program's
names, and its labels are its function's own:

```
fn border_flash(n: byte) {
    asm {
        ld a, (n)             ; the program's names
        ld b, a
    again:
        ld a, b
        and 7
        out (0xFE), a
        djnz again
    }
}
```

The compiler reads what each instruction does (the registers and flags
it changes, the memory it touches), so the code around the block stays
correct. What it cannot follow (a jump out of the block, `SP` changed)
is an error, or treated as changing everything, with a warning that says
why.

An `asm fn` is a whole function in assembly; its parameters come in the
registers its signature says, and it ends with its own `ret`:

```
asm fn screen_byte(x: byte in C, y: byte in B): *byte in HL {
    ...
    ret
}
```

A file of assembly joins the program with `import asm`; its routines are
declared as `asm fn` without a body:

```
import asm "routines.asm"
asm fn print_at(x: byte in B, y: byte in C, s: *byte in HL)
```

The assembly is SjASMPlus's syntax: [The assembler](08-assembler.md).
