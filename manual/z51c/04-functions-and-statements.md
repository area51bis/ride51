# Functions and statements

Part of the [Z51 manual](README.md).

## Functions and parameters

```
fn add(a: byte, b: byte): byte {
    return a + b
}
fn beep_ok(freq: word, ms: byte = 10) { ... }   // a default value
```

- The result's type follows `:`; no result is `void` (or nothing).
- **The registers**: by default the parameters go in registers, bytes
  in A, B, C, D, E and words (and pointers) in HL, DE, BC, each in the
  first one free; a result comes back in A (a byte), HL (a word or a
  pointer) or the carry flag (a `bool`: `if hit(x, y)` is one jump). A
  signature may say its own:

  ```
  fn hit(x: byte in B, y: byte in C): bool in zero { ... }
  fn draw(s: *Sprite) keeps BC, DE { ... }      // BC and DE kept for the caller
  ```

  A `bool` result can be `in carry` or `in zero`. `keeps` names registers
  the function leaves as it found them. An `inline fn` has no registers:
  its parameters and result go where the code that uses it needs them.
- `inline fn` is copied into each call. When its body is one call or
  one returned expression, the arguments go straight where its parameters
  are used: nothing is copied into them. A parameter given a number (one
  the body does not change) is that number in the copy: what it decides
  is decided while compiling (`if`, `when`), and only the way taken goes
  in.
- **Recursion** needs no keyword: the compiler finds it. A function in a
  cycle of calls saves its locals around the calls that can come back to
  it (locals are not on the stack otherwise); the editor shows it.
- `interrupt fn tick() { ... }` is the program's interrupt: it runs 50
  times a second (the screen's frame), in IM 2; one per program. Without
  one, the ROM's (IM 1) runs. A function called from the interrupt and
  from the program is an error.
- `asm fn` is a function written in assembly; see
  [Machine access](05-machine-access.md#inline-assembly).

## imm parameters

An `imm` parameter lives in the code, in the immediate operand of the
instructions that use it (self-modifying code): the call writes the
value there, and the body reads no memory and no register for it.

```
asm fn fill(dst: *byte in HL, count: byte imm, value: byte imm) {
    ld b, count        ; this instruction's operand is the parameter
loop:
    ld (hl), value     ; so is this one's: the call writes both
    inc hl
    djnz loop
    ret
}

fill(0x5800, 32, 0x38)
```

- In an `asm fn`, an `imm` parameter may stand where an instruction takes
  a number of its size: `n` (`ld b,n`, `cp n`, `add a,n`), `nn`
  (`ld hl,nn`, `jp nn`), `(nn)` (`ld a,(nn)`) or `(ix+d)`'s `d`. In a
  Z51 function the compiler puts it in its own instructions; it is
  read-only there.
- When every call passes the same constant, nothing is written: the value
  is in the code from the start.
- Not allowed: a recursive function, one called through a pointer, from
  assembly, `inline`, in a `bank`, or the parameter also `in` a register.
- **The compiler tells whether it pays**: it compares the function with
  and without `imm` and says what a call and a loop turn cost
  ("+38 T-states a call, -10 a turn": it pays from 4 turns). Slower both
  ways is a warning (`imm-slower`). Code in contended memory (4000h-7FFFh)
  is a warning too (`contended`).
- The debugger shows the parameter's current value, read from the code.

## Statements

```
x = 5
x += 1                        // -= *= /= %= &= |= ^= <<= >>=
x++
x--
a, b = b, a                   // both at once
f(x)
return
return value
```

### if

```
if lives == 0 {
    game_over()
} else if lives == 1 {
    warn()
} else {
    play()
}
```

No parentheses; the braces are always written. A condition is a `bool`:
`if count` is an error, `if count != 0` is the test.

### Loops

```
loop { ... }                  // for ever (break leaves it)
while x < 10 { ... }
do { ... } while is_key_down(KEY_SPACE)
repeat 8 { ... }              // 8 times; repeat 0 is 256 times
```

### for

`for` goes through a range, the elements of an array, or memory from a
pointer. Its variable is read-only, and its type may be written
(`for i: word in 0..767`, `for e: *Enemy in &enemies`).

**Ranges**:

```
for i in 0..31 { ... }        // 0 to 31: both ends
for i in 0..<n { ... }        // 0 to n - 1: none when n is 0
for i in 10..1 by -1 { ... }  // down
for i: word in 0..767 { ... } // a word counter
```

`a..b` includes `b`; `a..<b` stops before it. `0..<n` is the loop over a
count: with a byte `n` of 0, `0..n - 1` would be 0 to 255 and run 256
times.

**Arrays**:

```
for b in bytes { ... }             // each value
for e in &enemies { e->hp -= 1 }   // each element's address: e is a *Enemy
for e, i in &enemies { ... }       // and its index
```

Arrays of structs go only by address (`&enemies`), never by copying each
element.

**Through a pointer**: a pointer has no length, so the loop says where it
ends, with `while` or with a slice.

```
for c in s while c != 0 { print_char(c) }    // a text up to its 0
for c in s while c != '$' { ... }            // up to a '$' (CP/M's end)
for w in table while w != 0xFFFF { ... }     // words, from a *word
```

- `while` takes any condition on the element: each element is read once
  into the variable, the condition tested on it, and the body runs only
  while it holds. The element that ends the loop (the 0) is read but not
  given to the body.
- The pointer only moves on: nothing compares addresses, so the test is
  one instruction on the byte just read (`or a`, `cp n`).
- The elements are the pointer's type: bytes from a `*byte`, words from a
  `*word`.

**Slices**: `p[a..<b]` and `p[a..b]` are the elements from `a` to `b` of
a pointer or an array, `b - a` of them (or `b - a + 1` with `..`); none
when the count is 0.

```
for c in s[0..<n] { ... }          // n characters from s
for b in buf[2..5] { ... }         // buf[2] to buf[5]
for p in &sprites[2..<5] { ... }   // their addresses
for c, i in s[0..<n] { ... }       // and their index, from 0
```

A slice can have a `while` too, and ends at whichever comes first: `for c
in s[0..<20] while c != 0` reads at most 20 characters. A slice goes only
after `for ... in`: `var t = buf[2..<5]` is an error.

**A step**: `by n` after an array or a slice walks it `n` elements at a
time; below 0, down. A slice going down writes its start first, as a
range does (`10..1 by -1`); `a..<b` only goes up.

```
for e in &enemies by -1 { ... }    // from the last to the first
for b in bytes by 2 { ... }        // bytes[0], bytes[2], ...
for c in s[9..2] by -1 { ... }     // s[9] down to s[2]
for c in s[0..<n] by 4 { ... }     // every fourth of n: (n + 3) / 4 of them
```

A pointer with only `while` has no end to start from, so it cannot go
down: give it a slice (`p[n..0] by -1`).

**The index** (`, i`) counts the turns from 0, whichever way the loop
goes. It is a byte when the loop has at
most 256 elements (an array of up to 256, a slice), and a word when it
may have more (a larger array, a pointer with `while`): `n += i` with a
byte `n` is then a `widen` warning.

`repeat` and a descending byte `for` are a `DJNZ` when the body leaves B
alone. A `for i` whose `i` is only the index of one array (or of two, in
a loop that calls nothing), `t[i]`, walks the array with a pointer
instead: no address is made from `i` each turn. The debugger then shows
`i` as "optimized out".

`break` and `continue` act on the innermost loop, or on a named one:

```
search: for y in 0..23 {
    for x in 0..31 {
        if map[y][x] == DOOR { break search }
    }
}
```

### when, fall

```
when key {
    'Q': up()
    'O', 'P': turn(key)       // several values
    '0'..'9': digit(key - '0')     // a range
    FIRE: {
        fire()
        fall                  // goes on into the next case, without testing it
    }
    JUMP: jump()
    else: idle()
}
```

- No case falls into the next one unless it ends with `fall`.
- A value in two cases is an error.
- On an enum, a value without a case is a warning (`missing-case`) unless
  there is an `else`.
- Close values become a jump table.

### x in

What a `when`'s case takes is also a condition: `x in [...]` with values
and ranges, or `x in a..b` (Pascal's `in`):

```
if key in ['Q', 'O', 'P'] { ... }
if x in 8..247 { ... }                 // one compare: SUB 8 / CP 240
if tile in [WALL, DOOR, 20..29] { ... }
var solid = tile in [WALL, DOOR]       // a bool
```

- `x` is read once; the values are numbers the compiler knows, as a
  case's, and `x` a byte, a word or an enum.
- Values that touch become one range: `[3, 4, 5, 6]` is `3..6`, and a
  byte's range is one compare.
