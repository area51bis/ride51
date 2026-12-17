# Introduction

Part of the [Z51 manual](README.md).

## What Z51 is

Z51 is a programming language made for the Z80 and the ZX Spectrum. It
reads like a modern language (no semicolons, `fn`, `var`, ranges, `when`)
and compiles to code close to what you would write by hand in assembly:

- **No hidden cost.** Every construct has one good translation to Z80
  code. `byte` is the natural type: arithmetic is done in the operands'
  type, never promoted to 16 bits, and a byte that becomes a word is a
  warning unless you write it. A pointer is visible where it is used
  (`p->x`, never a hidden dereference).
- **The machine within reach.** A parameter can say its register
  (`x: byte in B`), a result can be the carry flag, `mem[a]` reads and
  writes memory, `in` and `out` the ports; `interrupt fn` is the
  program's interrupt, and `asm { }` and `asm fn` put assembly wherever
  it pays.
- **Costs in sight.** RIDE51 shows each line's T-states as you write,
  and the compiler tells you what a choice costs.

z51c 0.5.0 is a first version: **the syntax will change** in the next
versions, after a review of the language. Programs written now will need
small changes then.

## A first program

```
// hello — a greeting in color

import "zx/screen"
import "zx/text"

fn main() {
    set_attr(Attr { ink: WHITE, paper: BLUE })
    clear_screen()
    set_attr(Attr { ink: YELLOW, paper: BLUE, bright: true })
    set_cursor_pos(9, 11)
    print("HELLO, SPECTRUM\0")
    set_border(BLUE)
    loop {
        halt()
    }
}
```

- `import "zx/screen"` and `import "zx/text"` bring in two modules of the
  Spectrum's [library](07-library.md): the screen's colors and clearing, and text.
- `fn main()` is where the program starts. When `main` returns, the
  program stops (interrupts off, `HALT`): a game or a demo ends in a
  `loop`.
- A string is exactly its bytes: `"HELLO, SPECTRUM\0"` ends in the 0
  that `print` looks for, because it is written there.
- `Attr { ink: YELLOW, paper: BLUE, bright: true }` is a value of
  `Attr`, a [bits type](03-types-and-data.md#bits): the attribute byte
  with its fields.

## Building and running it

**In RIDE51**: **File ▸ New project...**, the ZX Spectrum and the Z51
toolchain, with a first source; that source is the program. **Run ▸ Run**
(Shift+F10) builds it and runs it in ride-zx; **Run ▸ Debug** (Shift+F9)
runs it under the debugger, line by line. The editor marks errors and
warnings as you type and shows each line's T-states in the margin
(the margin's context menu, or Settings ▸ Editor). The examples in
`examples/z51` are Z51 projects, each built for the Spectrum, the CPC and the MSX
(all but `lines` and `mask`, which draw on a bitmap, also for the Master System and
the Game Gear; `clock` and `tune` also for the NES; all also for the C64, `lines`, `mask`,
`colors` and `sprites` on its bitmap). Each machine also has short
examples of its own hardware in `examples/<machine>/z51-*`: the Spectrum's
beeper, the ZX81's characters, the CPC's palette, hardware scroll and
interrupts, the MSX's AY envelope, the Master System's tiles and line
interrupt, the Game Gear's colors, the SG-1000's tiles' lines, the
ColecoVision's keypad, the NES's scroll and DMC, the SNES's HDMA, mode 7
and mosaic, the C64's raster, SID and raster interrupts, and the Atari's
tiles and display list interrupts.

**From the command line**:

```
z51c -o hello.tap hello.z51
ride-zx hello.tap
```

`z51c` writes a snapshot (`.sna`, the default), a tape (`.tap`, with its
BASIC loader) or the bare code (`.bin`); [the compiler](02-compiler.md)
has all its options.
