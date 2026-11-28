# The library

Part of the [Z51 manual](README.md).

The library is Z51 source in `data/z51/lib` (`zx/` for the Spectrum,
`common/` for any machine), brought in with `import`. Only the functions
a program calls go into it. Each function's documentation shows in the
editor (hover, completion), and its T-states in the margin of its
source.

Unless a module says otherwise, the library uses no system variables,
leaves IY alone and works in any interrupt mode. Coordinates are `x` (a
column, 0-31, or a pixel, 0-255) and `y` (a row, 0-23, or a pixel line,
0-191) from the top left.

## Screen and text

**screen** — the colours, attributes, clearing and scrolling, the border.

| Name | What it is |
|------|------------|
| `BLACK` ... `WHITE` | The colours 0-7: `BLACK`, `BLUE`, `RED`, `MAGENTA`, `GREEN`, `CYAN`, `YELLOW`, `WHITE` |
| `Attr` | An attribute: `bits Attr { ink: 3, paper: 3, bright: 1, flash: 1 }` |
| `border(c)` | The border's colour |
| `clear_screen(a)` | Pixels off, every attribute `a` |
| `clear_rect(x, y, w, h, a)` | The same in a rectangle of cells |
| `fill_attr(x, y, w, h, a)` | A rectangle of cells coloured |
| `scroll_up(a)` | The screen one row up, the new row `a` |
| `attr_addr(x, y)` | A cell's attribute address |
| `screen_addr(x, y)` | A cell's first pixel byte |
| `cell_pixels(a)` | The pixel address of the cell of an attribute address |

**text** — text at the cursor, at any pixel, and larger.

| Name | What it does |
|------|--------------|
| `set_cursor_pos(x, y)` | Where the next character goes (a cell) |
| `set_attr(a)`, `text_attr()` | The attribute the text gets |
| `print(s, n)` | `n` characters of `s`, or up to its 0 without `n` |
| `print_codes(s, n)` | The same, with the Spectrum's control codes: `INK`, `PAPER`, `FLASH`, `BRIGHT`, `INVERSE`, `OVER`, `AT`, `TAB`, each followed by its value (`"\{INK, RED}HI\0"`); a code's value 0 (`\{INK, BLACK}`) does not end the text |
| `print_char(c)` | One character |
| `print_num(n)` | A word in decimal |
| `print_digits(n, count)` | A word in `count` digits, with leading zeros |
| `print_hex(b)`, `print_hex_word(w)` | In hexadecimal |
| `print_px(x, y, s, n)`, `print_px_xor(...)` | At any pixel; XORed, printed again at the same place it is gone |
| `print_tall(x, y, s, n)` | Twice as tall |
| `print_big(x, y, s, n)` | Twice as tall and wide |
| `set_font(f)`, `char_gfx(c)` | Another font (96 characters of 8 bytes, from the space; `ROM_FONT` is the ROM's), a character's 8 bytes |
| `set_scroll(on)` | Past the last row, the screen goes up a row (`true`) or the text goes on at the top (`false`, the default) |

**graphics** — graphics of any size at any pixel, shifted as they are
drawn. A graphic is `w` bytes wide (8 pixels each) and `h` lines, its
lines from the top; a masked one has its mask byte before each byte of
graphic (the mask's 1s are what it covers). It takes `w + 1` bytes of each
line it is drawn on (the shift); attributes are not touched. Uses IX.

| Name | What it does |
|------|--------------|
| `draw_xor(x, y, gfx, w, h)` | XORed: drawn twice, it is gone |
| `draw_or(x, y, gfx, w, h)` | ORed onto what is there |
| `draw_mask(x, y, gfx, w, h)` | With its mask |
| `save_rect(x, y, w, h, buf)`, `restore_rect(...)` | A rectangle of pixels kept and put back |
| `pixel_addr(x, y)`, `next_line(p)` | A pixel's byte, the byte one line down |

**sprites** — the same graphics with their size in front: a sprite is
its width in bytes, its height in lines, then its lines.

```
const BALL: byte[2 + 8] = [1, 8, 0x3C, 0x7E, 0xFF, 0xFF, 0xFF, 0xFF, 0x7E, 0x3C]
sprite_xor(120, 80, &BALL[0])
```

| Name | What it does |
|------|--------------|
| `sprite_xor`, `sprite_or`, `sprite_mask(x, y, spr)` | Drawn as `draw_xor`, `draw_or`, `draw_mask` |
| `sprite_save(x, y, spr, buf)`, `sprite_restore(...)` | What is under it kept and put back |
| `sprite_save_size(spr)` | The bytes `sprite_save` needs |
| `boxes_touch(x1, y1, w1, h1, x2, y2, w2, h2)` | Whether two boxes overlap (collisions) |

## Keyboard

**keys** — the keyboard read directly, by half-rows: several keys at
once, no system variables.

| Name | What it is |
|------|------------|
| `KEY_A` ... `KEY_Z`, `KEY_0` ... `KEY_9`, `KEY_ENTER`, `KEY_SPACE`, `KEY_SHIFT`, `KEY_SYMBOL` | The keys |
| `key(k)` | Whether key `k` is down now |
| `any_key()` | Whether any key is down |
| `wait_key()` | Waits for every key up, then for one down |

```
if key(KEY_O) { x -= 1 }
if key(KEY_P) { x += 1 }
```

## Sound

**sound** — the beeper.

| Name | What it does |
|------|--------------|
| `beep(period, cycles)` | A tone: the speaker in and out `cycles` times, each half `period` loops long (longer, lower). Interrupts are off while it plays |

## Memory (fill, copy)

Copying and filling memory are built in: `copy(to, from, n)`,
`fill(to, v, n)` and `clear(a, v)` ([Machine access](05-machine-access.md)).

**strings** — texts ending in a 0.

| Name | What it does |
|------|--------------|
| `str_copy(dst, src)` | Copies `src` with its 0 |
| `str_compare(a, b)` | 0 when equal; else the first different character of `a` minus `b`'s (below 0: `a` goes first) |
| `LEN_Z` | The `n` of the print functions meaning "up to its 0" |

**random** — numbers that look random (a 16-bit xorshift: the same
series from the same seed).

| Name | What it does |
|------|--------------|
| `seed(s)` | Where the series starts |
| `random()`, `random_word()` | The next number: a byte, a word |

**bcd** — numbers in BCD, two decimal digits a byte, the lowest byte
first: scores past 65535 (6 digits in a `byte[3]`).

| Name | What it does |
|------|--------------|
| `bcd_add(v, n, x)`, `bcd_sub(v, n, x)` | Adds or takes away `x` (four BCD digits: `0x0150` is 150) from the `n`-byte number at `v`; `true` when it goes round |
| `bcd_less(a, b, n)` | Whether `a` is less than `b` |
| `bcd_text(v, n, out)` | Its digits as text |

## The ROM

**rom** — the Spectrum's ROM routines. A program that imports it keeps
the ROM's interrupt (IM 1) and IY at the system variables: it has no
`interrupt fn`.

| Name | What it does |
|------|--------------|
| `rom_putc(c)`, `rom_print(s, n)`, `rom_at(x, y)`, `rom_print_num(n)` | Text as PRINT writes it, with its control codes |
| `rom_cls()` | CLS |
| `rom_border(c)` | BORDER |
| `rom_beeper(period, cycles)` | BEEP's routine |
| `rom_inkey()` | As INKEY$, but each key once: the last key pressed since the last call, or 0 |
| `rom_plot(x, y)` | PLOT |
| `rom_load(addr, len)`, `rom_save(addr, len)` | Bytes from and to tape |
