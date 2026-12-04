# The library

Part of the [Z51 manual](README.md).

The library is Z51 source in `data/z51/lib` (`zx/` for the Spectrum,
`cpc/` for the Amstrad CPC, `common/` for any machine), brought in with
`import`. A module and a function have the same name and do the same on
both machines where both have them; what differs on the CPC is in
[The Amstrad CPC](#the-amstrad-cpc). Only the functions
a program calls go into it. Each function's documentation shows in the
editor (hover, completion), and its T-states in the margin of its
source.

Unless a module says otherwise, the library uses no system variables,
leaves IY alone and works in any interrupt mode. Coordinates are `x` (a
column, 0-31, or a pixel, 0-255) and `y` (a row, 0-23, or a pixel line,
0-191) from the top left.

## Screen and text

**screen** — the colors, attributes, clearing and scrolling, the border.
One set of colors (`set_ink`, `set_paper`, `set_bright`, `set_flash`, or
`set_attr` all at once): the cells text is printed in, and those
`clear_screen`, `clear_rect` and `scroll_up` clear, get it whole (black
ink on white paper until one is set); points, lines and shapes give a
cell only the colors set, the rest of its attribute kept (`KEEP`, the
default: the cells untouched). The same calls clear the CPC's screen (in
its background's pen).

| Name | What it is |
|------|------------|
| `BLACK` ... `WHITE` | The colors 0-7: `BLACK`, `BLUE`, `RED`, `MAGENTA`, `GREEN`, `CYAN`, `YELLOW`, `WHITE` |
| `Attr` | An attribute: `bits Attr { ink: 3, paper: 3, bright: 1, flash: 1 }` |
| `set_border(c)` | The border's color |
| `clear_screen()` | Pixels off, every cell in the colors set |
| `clear_rect(x, y, w, h)` | The same in a rectangle of cells |
| `fill_attr(x, y, w, h, a)` | A rectangle of cells colored `a` |
| `scroll_up()` | The screen one row up, the new row cleared |
| `get_attr_addr(x, y)` | A cell's attribute address |
| `get_cell_addr(x, y)` | A cell's first pixel byte |
| `get_cell_pixels(a)` | The pixel address of the cell of an attribute address |
| `set_ink(c)`, `set_paper(c)` | The ink and paper of the cells drawn in |
| `set_bright(on)`, `set_flash(on)` | Their bright and flash |
| `set_attr(a)`, `get_attr()` | All four at once, as an `Attr` |
| `KEEP` | For `set_ink` and `set_paper`: the cells points, lines and shapes are drawn in keep theirs, as BASIC's `INK 8` (the default); text and clearing keep the last color set |
| `set_cell_color(p)` | The cell of the pixel byte `p` in those colors |

**text** — text at the cursor, at any pixel, and larger.

| Name | What it does |
|------|--------------|
| `COLUMNS`, `ROWS` | The cells: 32 x 24 (the CPC's by its mode) |
| `set_cursor_pos(x, y)` | Where the next character goes (a cell) |
| `print(s, n)` | `n` characters of `s`, or up to its 0 without `n` |
| `print_codes(s, n)` | The same, with the Spectrum's control codes: `INK`, `PAPER`, `FLASH`, `BRIGHT`, `INVERSE`, `OVER`, `AT`, `TAB`, each followed by its value (`"\{INK, RED}HI\0"`); a code's value 0 (`\{INK, BLACK}`) does not end the text |
| `print_char(c)` | One character |
| `print_num(n)` | A word in decimal |
| `print_digits(n, count)` | A word in `count` digits, with leading zeros |
| `print_hex(b)`, `print_hex_word(w)` | In hexadecimal |
| `print_px(x, y, s, n)`, `print_px_xor(...)` | At any pixel; XORed, printed again at the same place it is gone |
| `print_tall(x, y, s, n)` | Twice as tall |
| `print_big(x, y, s, n)` | Twice as tall and wide |
| `set_font(f)`, `get_char_gfx(c)` | Another font (96 characters of 8 bytes, from the space; `ROM_FONT` is the ROM's), a character's 8 bytes |
| `set_scroll(on)` | Past the last row, the screen goes up a row (`true`) or the text goes on at the top (`false`, the default) |

**graphics** — the pixels: points, lines, rectangles and circles, and
graphics of any size at any pixel.

Points, lines and shapes are drawn pixel by pixel in the draw mode; what
falls outside the screen is not drawn (past the bottom, a circle's points
past an edge, a rectangle past the right edge). No pixel of a shape is
drawn twice, so a shape drawn with `DRAW_XOR` is whole, and drawn again it
is gone. The cells drawn in get **screen**'s `set_ink` and `set_paper`
(`KEEP`, the default: their attributes untouched).

| Name | What it does |
|------|--------------|
| `set_draw_mode(m)`, `get_draw_mode()` | How what follows is drawn: `DRAW_SET` (the pixels set, the default), `DRAW_RESET` (cleared), `DRAW_XOR` (turned over); the mode now |
| `draw_pixel(x, y)` | A point |
| `get_pixel(x, y)` | Whether the point is set |
| `draw_line(x1, y1, x2, y2)` | A line, both ends drawn |
| `draw_rect(x, y, w, h)`, `fill_rect(x, y, w, h)` | A rectangle of `w` x `h` pixels: its outline, filled |
| `draw_circle(cx, cy, r)` | A circle's outline (`r` 0: its centre) |

```
set_draw_mode(DRAW_XOR)
draw_circle(128, 96, 40)   // drawn
draw_circle(128, 96, 40)   // gone, the screen as it was
```

A graphic is `w` bytes wide (8 pixels each) and `h` lines, its lines from
the top; a masked one has its mask byte before each byte of graphic (the
mask's 1s are what it covers). It is drawn shifted to any pixel and takes
`w + 1` bytes of each line it is drawn on; attributes are not touched.
The graphics use IX.

| Name | What it does |
|------|--------------|
| `draw_xor(x, y, w, h, gfx)` | XORed: drawn twice, it is gone |
| `draw_or(x, y, w, h, gfx)` | ORed onto what is there |
| `draw_mask(x, y, w, h, gfx)` | With its mask |
| `save_rect(x, y, w, h, buf)`, `restore_rect(x, y, w, h, buf)` | `w` x `h` bytes of the screen from pixel (x, y)'s byte kept in `buf` (no header), and put back at the same place |
| `get_pixel_addr(x, y)`, `get_next_line(p)` | A pixel's byte, the byte one line down |

```
const BALL: byte[8] = [0x3C, 0x7E, 0xFF, 0xFF, 0xFF, 0xFF, 0x7E, 0x3C]
draw_xor(120, 80, 1, 8, BALL)
```

## Keyboard

**keys** — the keyboard read directly, by half-rows: several keys at
once, no system variables.

| Name | What it is |
|------|------------|
| `KEY_A` ... `KEY_Z`, `KEY_0` ... `KEY_9`, `KEY_ENTER`, `KEY_SPACE`, `KEY_SHIFT`, `KEY_SYMBOL` | The keys |
| `is_key_down(k)` | Whether key `k` is down now |
| `is_any_key_down()` | Whether any key is down |
| `wait_key()` | Waits for every key up, then for one down |

```
if is_key_down(KEY_O) { x -= 1 }
if is_key_down(KEY_P) { x += 1 }
```

## Sound

**notes** — notes and tunes, as **sound** and **ay** play them. A note
is MIDI's number: 60 the middle C (`NOTE_C4`), 69 the A of 440 Hz,
`OCTAVE` (12) an octave; the notes played go from 24 (`NOTE_C1`) to 127,
a number below 24 a rest (`REST`). A tune is a list of notes, each
followed by its length in frames (1-255, a fiftieth of a second each),
ending in `TUNE_END` (it stops) or `TUNE_LOOP` (it starts again). A program
that writes notes by name imports **notes** too.

```
import "notes"
const TUNE: byte[] = [NOTE_C4, 10, NOTE_E4, 10, NOTE_G4, 20, REST, 10, TUNE_END]
```

| Name | What it is |
|------|------------|
| `NOTE_C4` ... `NOTE_B4` | The fourth octave (`NOTE_CS4`: C sharp); `NOTE_C4 + OCTAVE` is an octave up |
| `NOTE_C1`, `OCTAVE`, `REST` | The lowest note, an octave, a rest |
| `TUNE_END`, `TUNE_LOOP` | A tune's end: it stops, it starts again |

**sound** — the beeper. Each sound takes the processor while it plays,
with interrupts off (on again after it); the border keeps its color.
Pitches are the 48K's: the 128K's are 1% higher.

| Name | What it does |
|------|--------------|
| `beep(period, cycles)` | A tone: the speaker in and out `cycles` times, each half `period` loops long (longer, lower) |
| `beep_note(note, frames)` | A note for `frames` fiftieths of a second (below 24, silence) |
| `beep_tune(tune)` | A tune, note after note, up to its `TUNE_END` or `TUNE_LOOP` (it does not play for ever) |
| `beep_noise(period, cycles)` | Noise: the speaker at random `cycles` times, each `period` loops long (longer, lower) |

**ay** — the AY-3-8912 of the 128K and the Pentagon: three channels
(`AY_A`, `AY_B`, `AY_C`) of tone, one noise, one envelope, and tunes
played on the channels. The functions write what the chip is to get;
`ay_update()` gives it to the chip and moves the tunes on a frame, so it is
called 50 times a second, from the program's `interrupt fn` or after
`halt()` in its loop. Nothing else writes the chip, so the interrupt and
the program never meet halfway through a register. On a 48K nothing
sounds. Pitches are the 128K's: the Pentagon's are 1% lower.

```
interrupt fn frame() { ay_update() }

fn main() {
    ay_set_volume(AY_A, 12)
    ay_play(AY_A, TUNE)
    ...
}
```

| Name | What it does |
|------|--------------|
| `ay_set_note(ch, note)`, `ay_set_tone(ch, period)` | A channel's tone: a note, or the chip's period (0-4095: 1773400 / (16 x Hz)) |
| `ay_set_volume(ch, v)` | Its volume: 0 (silent) to 15, or `AY_ENVELOPE` (the envelope's); its tune plays with it |
| `ay_set_mix(ch, tone, noise)` | What it plays: its tone, the noise, both or neither |
| `ay_set_noise(period)` | The noise's period, 0-31 (larger, lower) |
| `ay_set_envelope(period, shape)` | The envelope, started again: its period and its shape (0-15: 0 falls once, 8 falls again and again, 10 falls and rises, 12 rises again and again, 14 rises and falls, 13 rises and stays) |
| `ay_play(ch, tune)`, `ay_is_playing(ch)`, `ay_stop(ch)` | A tune on a channel (its tone on), whether it still plays, stopped |
| `ay_stop_all()` | Every channel silent, every tune stopped |
| `ay_update()` | A frame: the tunes on, the registers to the chip |

## Memory and texts

Copying and filling memory are built in: `copy(to, from, n)`,
`fill(to, v, n)` and `clear(a, v)` ([Machine access](05-machine-access.md)).

**strings** — texts ending in a 0.

| Name | What it does |
|------|--------------|
| `str_length(s)` | Its characters before its 0 |
| `str_copy(dst, src)` | Copies `src` with its 0 |
| `str_compare(a, b)` | 0 when equal; else the first different character of `a` minus `b`'s (below 0: `a` goes first) |
| `LEN_Z` | The `n` of the print functions meaning "up to its 0" |

## Numbers

`min(a, b)`, `max(a, b)`, `abs(x)`, and `sin`, `cos` and `sqrt` in
fixed point are built in ([Machine access](05-machine-access.md)).

**math** — integer square root, sine and cosine (the built-in ones are
in fixed point), and random numbers. An angle is a byte: a
whole turn is 256 (64 a right angle), so it goes round by itself. A sine
is -127 to 127, 127 being 1.

| Name | What it does |
|------|--------------|
| `int_sqrt(n)` | The largest `r` whose `r * r` is `n` or less (a word in, a byte out) |
| `int_sin(a)`, `int_cos(a)` | The sine and cosine of the angle `a`: -127 to 127 (a table of 256 bytes, there only when they are called) |

```
// a point at distance r and angle a from (cx, cy)
x = cx + (byte)((sword)int_cos(a) * (sword)r >> 7)
y = cy - (byte)((sword)int_sin(a) * (sword)r >> 7)
```

Random numbers (a 16-bit xorshift: the same series from the same seed):

| Name | What it does |
|------|--------------|
| `set_random_seed(s)` | Where the series starts |
| `randomize()` | A series that differs from one run to the next: the seed mixed with the Z80's R register. Call it after something the player does (`wait_key()`): the time it took makes the difference |
| `get_random(n)`, `get_random_word(n)` | The next number, a byte or a word: 0 to `n - 1`, each as likely; without `n` (or `n` 0), any (0-255, 0-65535) |

**bcd** — numbers in BCD, two decimal digits a byte, the lowest byte
first: scores past 65535 (6 digits in a `byte[3]`).

| Name | What it does |
|------|--------------|
| `bcd_add(v, n, x)`, `bcd_sub(v, n, x)` | Adds or takes away `x` (four BCD digits: `0x0150` is 150) from the `n`-byte number at `v`; `true` when it goes round |
| `bcd_is_less(a, b, n)` | Whether `a` is less than `b` |
| `bcd_to_text(v, n, out)` | Its digits as text |

## The Amstrad CPC

The CPC's library has **screen**, **graphics**, **text**, **keys**,
**ay** and **rom** (and **notes**, **strings**, **math**, **bcd** from
`common/`). The functions with the Spectrum's names do what the
Spectrum's do; the screen is the program's mode (`CPC_MODE`,
[The compiler](02-compiler.md)): 160 x 200 pixels in 16 pens (mode 0),
320 x 200 in 4 (mode 1), 640 x 200 in 2 (mode 2). An x is a `ScreenX`: a byte
in mode 0, a word in modes 1 and 2; `SCREEN_W` (a `ScreenX`) and `SCREEN_H`
are the screen's size. A program for both machines declares its x as `ScreenX`.

Colors are pens (BASIC's `PEN`, `PAPER` and `INK`): each pixel keeps a
pen, and each pen has one of the CPC's 27 colors; changing a pen's color
changes at once what was drawn with it. Points, lines, shapes and text
are drawn with the pen `set_pen` chose (pen 1 at the start) on the
background's (`set_background_pen`: pen 0). `clear_screen()`,
`clear_rect` and `scroll_up()` are the Spectrum's calls: only how the
colors are chosen differs, so a program for both machines keeps only that
under `#if CPC`.

**screen**

| Name | What it is |
|------|------------|
| `BLACK` ... `BRIGHT_WHITE` | The 27 colors, the firmware's numbers 0-26 (`BLUE` 1, `BRIGHT_YELLOW` 24, `PASTEL_GREEN` 25...) |
| `set_pen(pen)` | The pen points, lines, shapes and text are drawn with (`PEN`) |
| `set_background_pen(pen)` | The background's pen: text's background, `DRAW_RESET`'s, what the clearing leaves (`PAPER`) |
| `set_pen_color(pen, color)` | A pen's color (pens 0-15; 16 is the border; `INK`) |
| `set_border(color)` | The border's color |
| `clear_screen()` | Every pixel in the background's pen |
| `clear_rect(x, y, w, h)` | A rectangle of cells (8 x 8 pixels) in it |
| `scroll_up()` | The screen one row of cells up, the new row in it |

**graphics** — the Spectrum's functions. Points, lines and shapes
(`set_draw_mode`, `draw_pixel`, `get_pixel`, `draw_line`, `draw_rect`,
`fill_rect`, `draw_circle`) are drawn with the pen (`DRAW_SET`), the
background's (`DRAW_RESET`) or the pen XORed (`DRAW_XOR`); `get_pen(x, y)`
gives a point's pen. The graphics (`draw_xor`, `draw_or`, `draw_mask`,
`save_rect`, `restore_rect`, `get_pixel_addr`, `get_next_line`) have the
Spectrum's names and are in the mode's own bytes, as the screen holds
them: each pixel's pen in its bits, 2 pixels a byte in mode 0, 4 in mode
1, 8 in mode 2; `w` is the graphic's bytes a line, as on the Spectrum.
`draw_xor` XORs its bits into the screen's, `draw_or` ORs them, and
`draw_mask` puts the graphic's bits where its mask's are 1. Each machine
and mode has its own graphics: a program for several keeps each one's
behind `#if` (`examples/z51/bounce`). At any x, a graphic takes one
byte more of each line for the shift. What falls outside the screen is
not drawn.

**text** — the cells are 8 x 8 pixels: 20, 40 or 80 columns by the mode
(`COLUMNS`), 25 rows (`ROWS`). The characters are the firmware's, copied
from its ROM the first time one is printed, with the pen on the
background's:
`set_cursor_pos`, `print`, `print_char`, `print_num`, `print_digits`,
`print_hex`, `print_hex_word`, `print_px` and `print_px_xor` (its
pixels in the ink, ORed or XORed, the others untouched), `print_tall`,
`print_big`, `set_font`, `get_char_gfx`, `set_scroll` (the new row in
the background's pen).

**keys** — the keyboard read directly: `is_key_down`,
`is_any_key_down`, `wait_key` and the CPC's keys: `KEY_A` ... `KEY_Z`,
`KEY_0` ... `KEY_9`, `KEY_SPACE`, `KEY_ENTER` (the big RETURN;
`KEY_SMALL_ENTER` the keypad's), `KEY_SHIFT`, `KEY_CONTROL`, `KEY_COPY`,
`KEY_ESC`, the cursor keys (`KEY_UP`...), `KEY_F0` ... `KEY_F9`, the rest
by the name on the key, and the joystick (`KEY_JOY_UP`,
`KEY_JOY_FIRE1`...).

**ay** — the same as the Spectrum's: the CPC's AY at 1 MHz, through
its PPI; `ay_update()` from the `interrupt fn`.

```
import "screen"
import "graphics"

fn main() {
    set_pen_color(1, BRIGHT_YELLOW)
    clear_screen()
    draw_circle(SCREEN_W / 2, 100, 60)   // the middle in any mode
    loop { halt() }
}
```

**rom** — the CPC's firmware, through its jumpblock. A program that
imports it keeps the firmware (the ROMs, its interrupt: no
`interrupt fn`; its inks), its mode set through it at the start; `halt()`
waits for the next frame. It runs from a tape or a disk (no `.sna`: the
firmware is set up by `RUN"`); from a disk the program starts AMSDOS
again, so its files are the disk's.

| Name | What it does |
|------|--------------|
| `rom_putc(c)`, `rom_print(s, n)`, `rom_set_cursor_pos(x, y)`, `rom_print_num(n)` | Text as PRINT writes it (TXT OUTPUT), with its control codes |
| `rom_set_pen(p)`, `rom_set_paper(p)` | The text's pens |
| `rom_clear_screen()` | CLS |
| `rom_set_mode(m)`, `rom_set_ink(pen, color)`, `rom_set_border(color)` | MODE, INK, BORDER |
| `rom_get_key()`, `rom_wait_key()` | The last key pressed (0: none); a key, waited for |
| `rom_plot(x, y)`, `rom_move_to(x, y)`, `rom_draw_to(x, y)` | PLOT, MOVE, DRAW: x 0-639, y 0-399 from the bottom |
| `rom_sound(period, length, volume)` | SOUND on channel A; false if its queue is full |
| `rom_load(name, addr)`, `rom_save(name, addr, length)` | A binary file from or to the tape or the disk |

Not yet on the CPC: graphics in the mode's own bytes (several pens), the
beeper's **sound** (the CPC has none: **ay**), changing the mode while
the program runs.

## The ROM

**rom** — the Spectrum's ROM routines. A program that imports it keeps
the ROM's interrupt (IM 1) and IY at the system variables: it has no
`interrupt fn`.

| Name | What it does |
|------|--------------|
| `rom_putc(c)`, `rom_print(s, n)`, `rom_set_cursor_pos(x, y)`, `rom_print_num(n)` | Text as PRINT writes it, with its control codes |
| `rom_clear_screen()` | CLS |
| `rom_set_border(c)` | BORDER |
| `rom_beep(period, cycles)` | BEEP's routine |
| `rom_get_key()` | As INKEY$, but each key once: the last key pressed since the last call, or 0 |
| `rom_plot(x, y)` | PLOT |
| `rom_load(addr, len)`, `rom_save(addr, len)` | Bytes from and to tape |
