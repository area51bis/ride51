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
