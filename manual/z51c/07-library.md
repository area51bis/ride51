# The library

Part of the [Z51 manual](README.md).

The library is Z51 source in `data/z51/lib` (`zx/` for the Spectrum,
`cpc/` for the Amstrad CPC, `msx/` for the MSX, `sms/` for the Master
System, `gg/` for the Game Gear, `common/` for any machine), brought in with `import`, in two layers:

- **The common library**, imported by its name (`import "screen"`,
  `import "text"`, `import "graphics"`, `import "keys"`, `import
  "input"`, `import "sound"`, `import "notes"`, `import "sprites"`): the
  same names on every machine that has the thing, no prefix. Its modules are made of the machine's and cost
  nothing more (a call compiles to the machine's call).
- **Each machine's library**, imported with its folder (`import
  "zx/screen"`, `import "cpc/text"`): all of the machine, every name
  with its prefix (`zx_`, `cpc_`, `msx_`, `sms_`, `gg_`; constants `ZX_`...;
  types `ZxAttr`...); what is a chip's that more than one machine has,
  with the chip's (`tms_`, the TMS9918's on the MSX). Colors, the border, the screen modes and what
  only one machine has are there: a program for several machines sets
  them under `#if ZX` / `#elif CPC`...

What differs between machines is in [Amstrad CPC](#amstrad-cpc),
[MSX](#msx), [Master System](#master-system), [Game Gear](#game-gear),
[SG-1000](#sg-1000), [ColecoVision](#colecovision), [NES](#nes), [C64](#c64), [ZX81](#zx81),
[Atari](#atari) and [Game Boy](#game-boy). Only the
functions a program calls go into it. Each function's documentation shows in the
editor (hover, completion), and its T-states in the margin of its
source.

Unless a module says otherwise, the library uses no system variables,
leaves IY alone and works in any interrupt mode. Coordinates are `x` (a
column, 0-31, or a pixel, 0-255) and `y` (a row, 0-23, or a pixel line,
0-191) from the top left.

## Screen and text

**screen** (common) — the screen's size (`SCREEN_W`, `SCREEN_H`,
`ScreenX`), clearing and scrolling. A program whose modes have other sizes
(the CPC's modes, MSX's SCREEN 0 or 5 with others, the C64's multicolor
bitmap with others) has no `SCREEN_W`, `SCREEN_H`, `COLUMNS` or `ROWS`
constants that change: `get_screen_w()`, `get_screen_h()`, `get_columns()`
and `get_rows()` give the mode's as it runs (always there; with one mode
the constant's value, at no cost). **zx/screen** — the Spectrum's
colors, attributes and border, and its own names below.
One set of colors (`zx_set_ink`, `zx_set_paper`, `zx_set_bright`, `zx_set_flash`, or
`zx_set_attr` all at once): the cells text is printed in, and those
`clear_screen`, `clear_rect` and `scroll_up` clear, get it whole (black
ink on white paper until one is set); points, lines and shapes give a
cell only the colors set, the rest of its attribute kept (`ZX_KEEP`, the
default: the cells untouched). The same calls clear the CPC's screen (in
its background's pen).

| Name | What it is |
|------|------------|
| `ZX_BLACK` ... `ZX_WHITE` | The colors 0-7: `ZX_BLACK`, `ZX_BLUE`, `ZX_RED`, `ZX_MAGENTA`, `ZX_GREEN`, `ZX_CYAN`, `ZX_YELLOW`, `ZX_WHITE` |
| `ZxAttr` | An attribute: `bits ZxAttr { ink: 3, paper: 3, bright: 1, flash: 1 }` |
| `zx_set_border(c)` | The border's color |
| `clear_screen()` | Pixels off, every cell in the colors set |
| `clear_rect(x, y, w, h)` | The same in a rectangle of cells |
| `zx_fill_attr(x, y, w, h, a)` | A rectangle of cells colored `a` |
| `scroll_up()` | The screen one row up, the new row cleared |
| `Palette`, `set_palette(p)` | Colors of the machine's palette: `n` from `first`, in its own form (`imgconv --palette` makes them); the CPC's pens, the Master System's palettes, the MSX2's; nothing on the Spectrum and the MSX1 |
| `zx_get_attr_addr(x, y)` | A cell's attribute address |
| `zx_get_cell_addr(x, y)` | A cell's first pixel byte |
| `zx_get_cell_pixels(a)` | The pixel address of the cell of an attribute address |
| `zx_set_ink(c)`, `zx_set_paper(c)` | The ink and paper of the cells drawn in |
| `zx_set_bright(on)`, `zx_set_flash(on)` | Their bright and flash |
| `zx_set_attr(a)`, `zx_get_attr()` | All four at once, as an `ZxAttr` |
| `ZX_KEEP` | For `zx_set_ink` and `zx_set_paper`: the cells points, lines and shapes are drawn in keep theirs, as BASIC's `INK 8` (the default); text and clearing keep the last color set |
| `zx_set_cell_color(p)` | The cell of the pixel byte `p` in those colors |

**text** (common, on **zx/text**) — text at the cursor, at any pixel, and larger.

| Name | What it does |
|------|--------------|
| `COLUMNS`, `ROWS` | The cells: 32 x 24 (CPC: by its mode) |
| `get_columns()`, `get_rows()` | The cells in the mode now |
| `set_cursor_pos(x, y)` | Where the next character goes (a cell) |
| `print(s, n)` | `n` characters of `s`, or up to its 0 without `n` |
| `zx_print_codes(s, n)` | The same, with the Spectrum's control codes: `ZX_INK`, `ZX_PAPER`, `ZX_FLASH`, `ZX_BRIGHT`, `ZX_INVERSE`, `ZX_OVER`, `ZX_AT`, `ZX_TAB`, each followed by its value (`"\{ZX_INK, ZX_RED}HI\0"`); a code's value 0 (`\{ZX_INK, ZX_BLACK}`) does not end the text |
| `print_char(c)` | One character |
| `print_num(n)` | A word in decimal |
| `print_digits(n, count)` | A word in `count` digits, with leading zeros |
| `print_hex(b)`, `print_hex_word(w)` | In hexadecimal |
| `print_px(x, y, s, n)`, `print_px_xor(...)` | At any pixel; XORed, printed again at the same place it is gone |
| `print_tall(x, y, s, n)` | Twice as tall |
| `print_big(x, y, s, n)` | Twice as tall and wide |
| `set_font(f)`, `get_char_gfx(c)` | Another font (96 characters of 8 bytes, from the space; `ZX_ROM_FONT` is the ROM's), a character's 8 bytes |
| `set_scroll(on)` | Past the last row, the screen goes up a row (`true`) or the text goes on at the top (`false`, the default) |

**graphics** (common, on **zx/graphics**) — the pixels: points, lines, rectangles and circles, and
graphics of any size at any pixel.

Points, lines and shapes are drawn pixel by pixel in the draw mode; what
falls outside the screen is not drawn (past the bottom, a circle's points
past an edge, a rectangle past the right edge). No pixel of a shape is
drawn twice, so a shape drawn with `DRAW_XOR` is whole, and drawn again it
is gone. The cells drawn in get **screen**'s `zx_set_ink` and `zx_set_paper`
(`ZX_KEEP`, the default: their attributes untouched).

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
| `zx_get_pixel_addr(x, y)`, `zx_get_next_line(p)` | A pixel's byte, the byte one line down |

```
const BALL: byte[8] = [0x3C, 0x7E, 0xFF, 0xFF, 0xFF, 0xFF, 0x7E, 0x3C]
draw_xor(120, 80, 1, 8, BALL)
```

**zx/sprites** — sprites drawn in the bitmap (the Spectrum has none in
its hardware): an image at a pixel, shown or hidden, sprite 0 in front.
The program changes them and calls `zx_update_sprites()` once a frame,
after `halt()`: what each covered is put back and every sprite drawn
again, what is under it kept. `SPRITES` (default 8) sprites, each keeping
`SPRITE_BYTES` (default 48: a 16 x 16 image) of what is under it: defines
of the project (`-D`). An image whose lines do not fit there is drawn
only down to those that do; what passes the right edge or the bottom is
cut. The sprites take the ink of the cells they are in.

| Name | What it does |
|------|--------------|
| `ZxImage { w, h, masked, data }` | An image: `w` bytes by `h` lines, a graphic as **graphics** takes it, with its mask or ORed |
| `zx_set_sprite_image(s, img)` | Sprite `s` is `img` (a frame of an animation is another image) |
| `zx_set_sprite_pos(s, x, y)` | Its top left corner |
| `zx_show_sprite(s)`, `zx_hide_sprite(s)` | Shown, hidden |
| `zx_update_sprites()` | Everything changed onto the screen |
| `zx_set_sprites_xor()` | XORed instead: nothing kept (`SPRITE_BYTES` can be 1), each drawn again where it was to take it off; where they cross, their pixels turn over |
| `zx_set_sprites_cell_color(ink)` | The cells a sprite covers in `ink` (their paper kept), what they were put back after; `SPRITE_CELLS` cells each (default 9), the rows past them not colored |

```
const SHIP: ZxImage = ZxImage { w: 2, h: 16, masked: true, data: &SHIP_DATA[0] }
zx_set_sprite_image(0, &SHIP)
zx_show_sprite(0)
loop {
    halt()
    zx_set_sprite_pos(0, x, y)
    zx_update_sprites()
}
```

A 16 x 16 image with its mask costs about 12 000 T-states a frame, what
it covered put back included; XORed, about 7 500 each time it is drawn
(twice a frame when it moves).

## Keyboard

**keys** (common, on **zx/keys**) — the keyboard read directly, by half-rows: several keys at
once, no system variables.

| Name | What it is |
|------|------------|
| `KEY_A` ... `KEY_Z`, `KEY_0` ... `KEY_9`, `KEY_ENTER`, `KEY_SPACE`, `KEY_SHIFT`, `ZX_KEY_SYMBOL` | The keys |
| `is_key_down(k)` | Whether key `k` is down now |
| `is_any_key_down()` | Whether any key is down |
| `wait_key()` | Waits for every key up, then for one down |

```
if is_key_down(KEY_O) { x -= 1 }
if is_key_down(KEY_P) { x += 1 }
```

`get_key_down()` gives a key down now (0 with none), for a menu's
"press a key for left"; `zx_get_kempston()` the Kempston joystick's bits.

## Input

**input** (common) — two players' directions and buttons, the same on
every machine. `get_input(player)` (1 or 2) gives the bits down now:
`INPUT_UP`, `INPUT_DOWN`, `INPUT_LEFT`, `INPUT_RIGHT`, `INPUT_BUTTON_1`,
`INPUT_BUTTON_2`. Where a player's bits come from is chosen as the
program runs, `set_input_source(player, source)`; a source is a function,
so only the sources a program names go into it, and a call is one call
more (through a pointer).

| Source | What it reads |
|--------|---------------|
| `read_keys` | The player's keys: `set_input_keys(player, left, right, up, down, button_1, button_2)` (0: none); player 1's at the start `KEY_O`, `KEY_P`, `KEY_Q`, `KEY_A`, `KEY_SPACE`, `KEY_M`, player 2's none |
| `read_cursor` | The cursor keys and a button: 5 8 7 6 and 0 on Spectrum, cursors and COPY on CPC, cursors and SPACE on MSX |
| `read_kempston` | Spectrum Kempston joystick (port 1Fh; without the interface the port gives what the bus has) |
| `read_sinclair_1`, `read_sinclair_2` | Spectrum Sinclair joysticks: 6 7 9 8 0, 1 2 4 3 5 |
| `read_joystick_1`, `read_joystick_2` | CPC joysticks (fire 1 is button 1; joystick 2 on the keys 6 5 R T G F), MSX ports and the ColecoVision's controllers |
| `read_pad_1`, `read_pad_2` | Master System pads; the Game Gear's pad (`read_pad_1`; it has no second) |

At the start player 1 reads `read_keys` (the Master System's and the
Game Gear's `read_pad_1`), player 2 `read_sinclair_2` (`read_joystick_2`,
`read_pad_2`; nothing on the Game Gear). A source without a second button (the keyboard
joysticks, the Kempston) never gives `INPUT_BUTTON_2`.

```
import "input"
import "keys"

fn choose() {                        // "1 keys, 2 Kempston, 3 Sinclair"
    loop {
        if is_key_down(KEY_1) { return }
        if is_key_down(KEY_2) {
            set_input_source(1, read_kempston)
            return
        }
        if is_key_down(KEY_3) {
            set_input_source(1, read_sinclair_1)
            return
        }
    }
}

fn step() {
    var pad = get_input(1)
    if pad & INPUT_LEFT != 0 { x -= 1 }
    if pad & INPUT_BUTTON_1 != 0 { fire() }
}
```

## Sound

**notes** — notes and tunes, as **sound**, **zx/beeper**, the AY's and
the PSG's modules play them. A note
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

**sound** — notes and tunes on the machine's sound chip, the same on
every machine that has one: the Spectrum 128K's, the CPC's and the
MSX's AY, the Master System's and the Game Gear's PSG (the 48K has none: importing it is an
error). `SOUND_CHANNELS` (3) channels of tone, numbered from 0, each
with its volume. The functions write what the chip is to get;
`update_sound()` gives it to the chip and moves the tunes on a frame, so
it is called once a frame, from the program's `interrupt fn` or after
`halt()` in its loop. Tunes keep a tempo of 50 frames a second on every
machine. Each function compiles to the machine module's call: what else
the chip does (the AY's noise and envelope, the PSG's noise) is in that
module (**zx/ay**, **cpc/ay**, **msx/ay**, **sms/psg**, **gg/psg**).

```
import "sound"
import "notes"

interrupt fn frame() { update_sound() }

fn main() {
    set_volume(0, 12)
    play_tune(0, TUNE)
    ...
}
```

| Name | What it does |
|------|--------------|
| `set_note(ch, note)` | A channel's tone at a note (its tone on, its noise off) |
| `set_volume(ch, v)` | Its volume: 0 (silent) to 15; its tune plays with it |
| `play_tune(ch, tune)`, `is_tune_playing(ch)`, `stop_tune(ch)` | A tune on a channel, whether it still plays, stopped (the channel silent) |
| `stop_sound()` | Every channel silent, every tune stopped |
| `update_sound()` | A frame: the tunes on, the channels to the chip |

**sprites** — images at pixels, shown or hidden, sprite 0 in front, the
same on every machine: drawn in the bitmap on the Spectrum and the CPC
(**zx/sprites**, **cpc/sprites**), made of the sprite planes on the MSX,
the Master System and the Game Gear (**msx/sprites**, **sms/sprites**,
**gg/sprites**). An `Image` is the machine's (`ZxImage`, `CpcImage`,
`TmsImage`, `SmsImage`, `GgImage`), in its
own format; its other ways (the Spectrum's cells' color) are in the
machine's module. The program changes them and calls `update_sprites()`
once a frame, after `halt()`. `SPRITES` (default 8) and `SPRITE_BYTES`
are defines of the project (`-D`). Each function compiles to the
machine module's call.

The images are made from PNGs by RIDE51's `imgconv`: a folder's, or one:

```
import "sprites"
#include output "imgconv {machine} res/sprites"
#include output "imgconv {machine} res/logo.png"
```

A folder's `.png` files, by name, are each an `Image` named as its file
(`ship.png` is `SHIP`, `ship_1.png` `SHIP_1`; its bytes `SHIP_DATA`), their
patterns or sprite tiles one after another. One PNG is the image named. Each pixel takes the
machine's nearest color; a transparent one (alpha under 128) shows what
is behind. The Spectrum: dark pixels are paper, the others ink. The
CPC: the pens as the program starts (`--screen-mode {CPC_MODE}` with a mode
other than 1). The MSX: a layer for each color of the TMS9918's.
The Master System and the Game Gear: the sprites' palette as the program
starts. The MSX, the Master System, the Game Gear, the NES and the SNES take `--piece 16` (16 x 16 on
the MSX and the SNES, 8 x 16 on the others) and `--first n` (the first pattern or sprite tile, 0 by
default: two folders or images loaded must not share them; past the 256 there are, the SNES's 512,
an error; the SNES's of 16 x 16 with bits 0 and 4 clear).
`--palette` makes the images' colors the program's palette, `X_PALETTE`
(X the image's name, or the folder's: `SPRITES_PALETTE`), for
`set_palette` (the program imports `screen`): a PNG with a palette, its
colors (index i is color i: a pen on the CPC, the sprites' color on the
Master System, the Game Gear and the MSX2, where 0 is transparent); one without, its
colors as they come, from 1. A folder's PNGs: all with one palette or
none. On the Spectrum and the MSX1 the palette is empty and the colors
the nearest. The example `examples/z51/sprites` has a
ship and six balls on every machine.

| Name | What it does |
|------|--------------|
| `load_image(img)` | Its data where the sprites take it: the VRAM on the MSX and the Master System, nothing on the others |
| `set_sprite_image(s, img)`, `set_sprite_pos(s, x, y)` | Sprite s's image (a frame is another image), its top left corner; what passes the right edge or the bottom is cut |
| `show_sprite(s)`, `hide_sprite(s)` | Shown, hidden |
| `update_sprites()` | Every change on the screen at once |
| `set_sprites_xor()` | The bitmap's sprites XORed, no background kept (nothing on MSX and Master System) |
| `set_sprites_no_turns()` | The planes always in the sprites' order (nothing on Spectrum and CPC) |

**zx/beeper** — the Spectrum's speaker. Each sound takes the processor
while it plays, with interrupts off (on again after it); the border
keeps its color. Pitches are the 48K's: the 128K's are 1% higher.

| Name | What it does |
|------|--------------|
| `zx_beeper_play_tone(period, cycles)` | A tone: the speaker in and out `cycles` times, each half `period` loops long (longer, lower) |
| `zx_beeper_play_note(note, frames)` | A note for `frames` fiftieths of a second (below 24, silence) |
| `zx_beeper_play_tune(tune)` | A tune, note after note, up to its `TUNE_END` or `TUNE_LOOP` (it does not play for ever) |
| `zx_beeper_play_noise(period, cycles)` | Noise: the speaker at random `cycles` times, each `period` loops long (longer, lower) |

**zx/ay** — the AY-3-8912 of the 128K and the Pentagon: three channels
(`ZX_AY_A`, `ZX_AY_B`, `ZX_AY_C`) of tone, one noise, one envelope, and tunes
played on the channels. The functions write what the chip is to get;
`zx_ay_update()` gives it to the chip and moves the tunes on a frame, so it is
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
| `zx_ay_set_note(ch, note)`, `zx_ay_set_tone(ch, period)` | A channel's tone: a note, or the chip's period (0-4095: 1773400 / (16 x Hz)) |
| `zx_ay_set_volume(ch, v)` | Its volume: 0 (silent) to 15, or `ZX_AY_ENVELOPE` (the envelope's); its tune plays with it |
| `zx_ay_set_mix(ch, tone, noise)` | What it plays: its tone, the noise, both or neither |
| `zx_ay_set_noise(period)` | The noise's period, 0-31 (larger, lower) |
| `zx_ay_set_envelope(period, shape)` | The envelope, started again: its period and its shape (0-15: 0 falls once, 8 falls again and again, 10 falls and rises, 12 rises again and again, 14 rises and falls, 13 rises and stays) |
| `zx_ay_play(ch, tune)`, `zx_ay_is_playing(ch)`, `zx_ay_stop(ch)` | A tune on a channel (its tone on), whether it still plays, stopped |
| `zx_ay_stop_all()` | Every channel silent, every tune stopped |
| `zx_ay_update()` | A frame: the tunes on, the registers to the chip |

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

## Amstrad CPC

The CPC's library has **screen**, **graphics**, **text**, **keys**,
**ay** and **rom** (and **notes**, **strings**, **math**, **bcd** from
`common/`). The common modules do the same on it, and its own names
have `cpc_` where the Spectrum's have `zx_`; the screen is the program's mode (`CPC_MODE`,
[The compiler](02-compiler.md)): 160 x 200 pixels in 16 pens (mode 0),
320 x 200 in 4 (mode 1), 640 x 200 in 2 (mode 2). An x is a `ScreenX`: a byte
in mode 0, a word in modes 1 and 2; `SCREEN_W` (a `ScreenX`) and `SCREEN_H`
are the screen's size. A program for both machines declares its x as `ScreenX`.

A program that changes the mode as it runs names the other modes it uses
(`-D CPC_MODE_n`, or `-D CPC_MODE=any` for all three): only those modes'
code and tables go into it, and a program with one mode is as if the
others did not exist. With more than one mode `cpc_set_screen_mode(m)` sets
one of them, `cpc_current_screen_mode` is the mode now, `ScreenX` is a word,
and the sizes are the mode's: `get_screen_w()` and `get_columns()` (or
`CPC_SCREEN_W` and `CPC_COLUMNS`, variables; `SCREEN_W` and `COLUMNS` are
not defined). Choosing the mode's code costs a little on each call (a
point: 68 T-states more), never on each pixel.

Colors are pens (BASIC's `PEN`, `PAPER` and `INK`): each pixel keeps a
pen, and each pen has one of the CPC's 27 colors; changing a pen's color
changes at once what was drawn with it. Points, lines, shapes and text
are drawn with the pen `cpc_set_pen` chose (pen 1 at the start) on the
background's (`cpc_set_background_pen`: pen 0). `clear_screen()`,
`clear_rect` and `scroll_up()` are the Spectrum's calls: only how the
colors are chosen differs, so a program for both machines keeps only that
under `#if CPC`.

**screen**

| Name | What it is |
|------|------------|
| `CPC_BLACK` ... `CPC_BRIGHT_WHITE` | The 27 colors, the firmware's numbers 0-26 (`CPC_BLUE` 1, `CPC_BRIGHT_YELLOW` 24, `CPC_PASTEL_GREEN` 25...) |
| `cpc_set_pen(pen)` | The pen points, lines, shapes and text are drawn with (`PEN`) |
| `cpc_set_background_pen(pen)` | The background's pen: text's background, `DRAW_RESET`'s, what the clearing leaves (`PAPER`) |
| `cpc_set_pen_color(pen, color)` | A pen's color (pens 0-15; 16 is the border; `INK`) |
| `cpc_set_pen_colors(first, colors, n)` | n pens' colors from pen `first`, a byte each |
| `cpc_set_border(color)` | The border's color |
| `cpc_set_crtc_register(r, v)`, `cpc_set_screen_offset(offset)` | A CRTC register; where the screen starts (bytes, even: a hardware scroll) |
| `cpc_set_every_interrupt(on)`, `cpc_interrupt_index` | The interrupt fn at all six interrupts a frame (52 lines apart), which one now (0 the frame's) |
| `cpc_get_cell_addr(x, y)` | A cell's first line of pixels (the next ones 800h further each; 4, 2 or 1 bytes a line in modes 0, 1, 2) |
| `clear_screen()` | Every pixel in the background's pen |
| `clear_rect(x, y, w, h)` | A rectangle of cells (8 x 8 pixels) in it |
| `scroll_up()` | The screen one row of cells up, the new row in it |
| `cpc_set_screen_mode(m)` | With more than one mode: the screen in mode m (one of the program's), cleared to the background's pen, as BASIC's `MODE`; the pens keep their numbers |
| `cpc_current_screen_mode` | With more than one mode: the mode now (read only) |

**graphics** — the common functions. Points, lines and shapes
(`set_draw_mode`, `draw_pixel`, `get_pixel`, `draw_line`, `draw_rect`,
`fill_rect`, `draw_circle`) are drawn with the pen (`DRAW_SET`), the
background's (`DRAW_RESET`) or the pen XORed (`DRAW_XOR`); `cpc_get_pen(x, y)`
gives a point's pen. The graphics (`draw_xor`, `draw_or`, `draw_mask`,
`save_rect`, `restore_rect`, `cpc_get_pixel_addr`, `cpc_get_next_line`) have the
common names and are in the mode's own bytes, as the screen holds
them: each pixel's pen in its bits, 2 pixels a byte in mode 0, 4 in mode
1, 8 in mode 2; `w` is the graphic's bytes a line, as on the Spectrum.
`draw_xor` XORs its bits into the screen's, `draw_or` ORs them, and
`draw_mask` puts the graphic's bits where its mask's are 1. Each machine
and mode has its own graphics: a program for several keeps each one's
behind `#if` (`examples/z51/mask`). At any x, a graphic takes one
byte more of each line for the shift. What falls outside the screen is
not drawn. `cpc_draw_xor_masked` XORs a masked graphic's graphic alone
(its mask not used).

**sprites** — as **zx/sprites** (`CpcImage`, `cpc_set_sprite_image`,
`cpc_set_sprite_pos`, `cpc_show_sprite`, `cpc_hide_sprite`,
`cpc_update_sprites`, `cpc_set_sprites_xor`), the images in the mode's
own bytes, x a `ScreenX`. `SPRITE_BYTES` by default keeps a 16 x 16
image in the program's mode (144 bytes in mode 0 or with more modes, 80
in mode 1, 48 in mode 2). A mode set as the program runs: hide the
sprites first. A 16 x 16 image with its mask in mode 1 costs about
29 000 T-states a frame (a frame is about 80 000); at a byte's first
pixel, about 18 000.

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
`CPC_KEY_SMALL_ENTER` the keypad's), `KEY_SHIFT`, `CPC_KEY_CONTROL`, `CPC_KEY_COPY`,
`CPC_KEY_ESC`, the cursor keys (`CPC_KEY_UP`...), `CPC_KEY_F0` ... `CPC_KEY_F9`, the rest
by the name on the key, and the joystick (`CPC_KEY_JOY_UP`,
`CPC_KEY_JOY_FIRE1`...).

**cpc/ay** — **zx/ay**'s functions as `cpc_ay_...`: the CPC's AY at 1 MHz, through
its PPI; `cpc_ay_update()` from the `interrupt fn`.

```
import "cpc/screen"
import "cpc/graphics"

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
| `cpc_rom_putc(c)`, `cpc_rom_print(s, n)`, `cpc_rom_set_cursor_pos(x, y)`, `cpc_rom_print_num(n)` | Text as PRINT writes it (TXT OUTPUT), with its control codes |
| `cpc_rom_set_pen(p)`, `cpc_rom_set_paper(p)` | The text's pens |
| `cpc_rom_clear_screen()` | CLS |
| `cpc_rom_set_mode(m)`, `cpc_rom_set_ink(pen, color)`, `cpc_rom_set_border(color)` | MODE, INK, BORDER |
| `cpc_rom_get_key()`, `cpc_rom_wait_key()` | The last key pressed (0: none); a key, waited for |
| `cpc_rom_plot(x, y)`, `cpc_rom_move_to(x, y)`, `cpc_rom_draw_to(x, y)` | PLOT, MOVE, DRAW: x 0-639, y 0-399 from the bottom |
| `cpc_rom_sound(period, length, volume)` | SOUND on channel A; false if its queue is full |
| `cpc_rom_load(name, addr)`, `cpc_rom_save(name, addr, length)` | A binary file from or to the tape or the disk |

Not yet on the CPC: graphics in the mode's own bytes (several pens).

## MSX

The MSX's library has **screen**, **graphics**, **text**, **keys** and
**ay** (and **notes**, **strings**, **math**, **bcd** from `common/`).
The screen is the program's mode (`MSX_SCREEN`, [The compiler](02-compiler.md)),
SCREEN 2 by default: 256 x 192 pixels, 32 x 24 cells, as the
Spectrum's (`ScreenX` is a byte), in the VDP's memory (VRAM), which the
library reads and writes through the VDP's ports with the interrupts
held. The common modules do the same on it. Its names have `tms_`
(the screen, text, graphics and sprites: the TMS9918's) or `msx_` (the
rest) where the Spectrum's have `zx_`.

The other modes, as MSX-BASIC's SCREEN:

- **SCREEN 0**: text of 40 x 24 characters (6 x 8 pixels, the font's
  left 6), in one ink and paper for the whole screen (its paper is the
  border too: `tms_set_border` does nothing). No graphics, no sprites.
- **SCREEN 1**: text of 32 x 24 characters; `tms_set_ink` and `tms_set_paper`
  color every character at once. No graphics.
- **SCREEN 3**: 64 x 48 blocks of 4 x 4 pixels, each one color; x and y
  are SCREEN 2's (0-255, 0-191). `draw_pixel`, `get_pixel` (not the
  paper), `draw_line`, `draw_rect`, `fill_rect` and `draw_circle` draw
  blocks in the ink (`DRAW_SET`), the paper (`DRAW_RESET`) or the ink
  XORed (`DRAW_XOR`), each block once; `clear_screen` makes them all
  the paper. No text, no `clear_rect`, `scroll_up` or `tms_get_cell_addr`.

In SCREEN 0 and 1 the text is in the names (`tms_get_cell_addr` gives a
character's), the font in the patterns: `set_font` shows another at
once. What a mode does not have is not in a program of that mode alone
(importing graphics in SCREEN 0 or 1, or text in SCREEN 3, is an
error). A program with more than one mode (`MSX_SCREEN_n`) has each
mode's code, and only those modes': `tms_set_screen_mode(m)` sets one,
`tms_current_screen_mode` is the mode now; there, a function called in a
mode that does not have it does not draw what it should.

Colors are the Spectrum's way: each line of 8 pixels has an ink (its 1s)
and a paper (its 0s), from the TMS9918's 16 colors. `tms_set_ink` and
`tms_set_paper` set them: text and clearing give the lines they touch both
(white on dark blue at the start, BASIC's `COLOR 15,4`), points, lines
and shapes only those set (`TMS_KEEP`, the default, keeps them).

**screen**

| Name | What it is |
|------|------------|
| `TMS_TRANSPARENT`, `TMS_BLACK` ... `TMS_WHITE` | The 16 colors: `TMS_TRANSPARENT` (the border shows), `TMS_BLACK`, `TMS_MEDIUM_GREEN`, `TMS_LIGHT_GREEN`, `TMS_DARK_BLUE`, `TMS_LIGHT_BLUE`, `TMS_DARK_RED`, `TMS_CYAN`, `TMS_MEDIUM_RED`, `TMS_LIGHT_RED`, `TMS_DARK_YELLOW`, `TMS_LIGHT_YELLOW`, `TMS_DARK_GREEN`, `TMS_MAGENTA`, `TMS_GRAY`, `TMS_WHITE` |
| `tms_set_ink(c)`, `tms_set_paper(c)`, `TMS_KEEP` | The colors, as on the Spectrum |
| `tms_set_border(c)` | The border's color |
| `clear_screen()`, `clear_rect(x, y, w, h)`, `scroll_up()` | As on the Spectrum |
| `tms_get_cell_addr(x, y)` | A cell's first pattern byte in VRAM (its colors `TMS_VRAM_COLORS` further); SCREEN 0 and 1: its name |
| `tms_set_screen_mode(m)` | With more than one mode: the screen in SCREEN m (one of the program's), its tables set up again (SCREEN 0 and 1: the BIOS's font), cleared in the colors set; the border and the sprites kept |
| `tms_current_screen_mode` | With more than one mode: the mode now (read only) |
| `msx_get_frame_rate()` | The frames a second: 60, or 50 on a European MSX |
| `tms_write_vram(a, v)`, `tms_read_vram(a)` | A VRAM byte |
| `tms_fill_vram(a, v, n)`, `tms_copy_to_vram(a, src, n)`, `tms_copy_from_vram(a, dst, n)` | Many |
| `tms_set_vdp_register(r, v)` | A VDP register |
| `msx_set_palette(i, colors, n)` | MSX2: n colors of the palette from color i, two bytes each (0RRR0BBB, 00000GGG) |
| `TMS_VRAM_PATTERNS`, `TMS_VRAM_NAMES`, `TMS_VRAM_SPRITES`, `TMS_VRAM_COLORS`, `TMS_VRAM_SPRITE_PATTERNS` | Where the tables are (the patterns and names differ by mode: variables with more than one that differ) |
| `tms_hold_interrupts()`, `tms_release_interrupts()` | For code of your own that reaches the VDP |

**graphics** — the common functions and the Spectrum's graphics (one bit a pixel,
the same bytes): `set_draw_mode`, `draw_pixel`, `get_pixel`, `draw_line`,
`draw_rect`, `fill_rect`, `draw_circle`, `draw_xor`, `draw_or`,
`draw_mask`, `tms_get_pixel_addr` (a VRAM address); `save_rect` keeps each
byte's pattern and colors, so its buffer is `w * h * 2` bytes. Each
point is a read and a write of VRAM, so shapes draw more slowly than on
the Spectrum (a filled rectangle, set or cleared, writes its whole bytes
without reading them).

**text** — the common functions (no `zx_print_codes`). The
characters are the BIOS's (where its address at 0004h says) unless
`set_font` gives others.

**keys** — the keyboard read directly: `is_key_down`,
`is_any_key_down`, `wait_key` and the MSX's keys: `KEY_A` ... `KEY_Z`,
`KEY_0` ... `KEY_9`, `KEY_SPACE`, `KEY_ENTER` (RETURN), `KEY_SHIFT`,
`MSX_KEY_CONTROL`, `MSX_KEY_GRAPH`, `MSX_KEY_CODE`, `MSX_KEY_CAPS_LOCK`, `MSX_KEY_ESC`,
`MSX_KEY_TAB`, `MSX_KEY_STOP`, `MSX_KEY_BS`, `MSX_KEY_SELECT`, `MSX_KEY_HOME`, `MSX_KEY_INS`,
`MSX_KEY_DEL`, the cursor keys (`MSX_KEY_UP`...), `MSX_KEY_F1` ... `MSX_KEY_F5`, the
rest by the name on the key.

**msx/ay** — **zx/ay**'s functions as `msx_ay_...`: the MSX's AY (its PSG) at 1.79 MHz,
through ports A0h and A1h; `msx_ay_update()` once a frame, from the
`interrupt fn` or after `halt()`. Tunes keep their tempo on a 60 Hz MSX
(they skip one frame in six).

**rom** — the BIOS's routines. A program that imports it keeps the
BIOS's interrupt (no `interrupt fn`), and its screen mode is set through
the BIOS (COLOR 15,4,4), so what the BIOS keeps is right; the other
modules still work. `tms_set_screen_mode` does not tell the BIOS: its
routines that draw keep the mode it started in.

| Name | What it does |
|------|--------------|
| `msx_rom_putc(c)`, `msx_rom_print(s, n)`, `msx_rom_print_num(n)` | Text at the graphics cursor, as PRINT #1 draws it (GRPPRT); 13 or 10 a new line |
| `msx_rom_set_cursor_pos(x, y)` | The cursor at column x, row y |
| `msx_rom_set_colors(ink, paper)`, `msx_rom_set_border(c)` | COLOR |
| `msx_rom_clear_screen()` | CLS |
| `msx_rom_beep()` | BEEP |
| `msx_rom_get_key()` | As INKEY$: the next key from the BIOS's buffer, or 0 |
| `msx_rom_wait_key()` | The next key, waited for |
| `msx_rom_get_stick(n)` | STICK: 0 none, 1 up ... 8 up left; `n` 0 the cursor keys, 1 and 2 the joysticks |
| `msx_rom_get_trigger(n)` | STRIG: `n` 0 SPACE, 1 and 2 the joysticks' first button, 3 and 4 their second |
| `msx_rom_load(addr, len)`, `msx_rom_save(addr, len)` | Bytes from and to tape, as one block; false on an error |

There is no `rom_plot`: the MSX's BIOS draws points only for BASIC's
PSET; graphics' `draw_pixel` does it. On C-BIOS keys reach the BIOS's
buffer only after some seconds (C-BIOS leaves its keyboard scan's
counter unset), and its tape routines work only with fast load.

**sprites** — the VDP's 32 sprites: one color each, 8 x 8 or 16 x 16
pixels, magnified or not; the lower number in front, at most four on a
line (the VDP leaves out the fifth's line). SCREEN 1-3 show them (SCREEN 0 has none: a
program of SCREEN 0 alone cannot import the module); `tms_set_screen_mode`
keeps them as they were, their size too.

| Name | What it does |
|------|--------------|
| `tms_set_sprite_size(size, magnified)` | `TMS_SPRITE_8` (the start's) or `TMS_SPRITE_16`; magnified, each pixel 2 x 2 |
| `tms_set_sprite_pattern(n, pattern)` | Pattern n: 8 bytes (0-255), or 32 at 16 x 16 (0-63: its quarters top left, bottom left, top right, bottom right) |
| `tms_put_sprite_plane(s, x, y, n, c)` | Sprite plane s (0-31) at (x, y) with pattern n in color c, as PUT SPRITE; x from -32 (partly left of the screen) to 255 |
| `tms_move_sprite_plane(s, x, y)`, `tms_set_sprite_plane_color(s, c)` | Its place, its color |
| `tms_hide_sprite_plane(s)`, `tms_hide_all_sprite_planes()` | Hidden until put or moved again |
| `msx_is_sprite_collision()` | Whether two sprites' pixels met in the last frame drawn |

The sprites of the common names (`SPRITES` of them, 8 by default) are
images made of the planes: an `TmsImage` is `w` x `h` pieces of the size
set (8 x 8 or 16 x 16) in `layers` laid over each other, each layer in
its color (`colors`), its patterns from `pattern` on (layer by layer,
each by rows) and their bytes at `data`; `tms_load_image(img)` puts
them in the VRAM. `tms_set_sprite_image`, `tms_set_sprite_pos` (x from
-32), `tms_show_sprite`, `tms_hide_sprite` change nothing on the screen
until `tms_update_sprites()` (once a frame), which gives the planes to
the shown sprites from plane 0, sprite 0 in front. With more planes on
a line than the VDP shows, the sprites take turns: the next frame a
sprite after starts the list, so each is seen; `tms_set_sprites_no_turns()`
keeps their order. A program using them leaves the planes to them. One
sprite of 2 x 2 pieces in 2 layers costs about 7 200 T-states a frame
(SCREEN 5: 9 000).

**tiles** — SCREEN 1 and 2's 256 tiles (the TMS9918's: `tms_tiles.inc`),
patterns of 8 x 8 with their colors, the cells showing them; text's font
is among them (a map's tiles after it). Mode 2's graphics draw in the
same tables: a program shows tiles or draws, not both.

| Name | What it does |
|------|--------------|
| `tms_set_tiles(first, tiles, colors, n)` | n tiles from `first`: 8 bytes each and their colors (SCREEN 2: 8 a tile, a line each, put in the three thirds; SCREEN 1: a byte a tile, its group of 8's) |
| `tms_put_tile(x, y, t)`, `tms_put_tiles(x, y, w, h, tiles)`, `tms_fill_tiles(x, y, w, h, t)` | A cell; a rectangle from an array of names; a rectangle of one |

Not yet on the MSX: the other screen modes.

## Master System

The Master System's library has **screen**, **tiles**, **sprites**,
**text**, **pads** and **psg** (and **notes**, **strings**, **math**,
**bcd** from `common/`). The screen is the VDP's mode 4: 32 x 24 cells
of 8 x 8 pixels (256 x 192), each showing a tile of 16 colors, and 64
sprites over them; there are no pixels to draw one at a time, no
graphics module. The VRAM is reached through the VDP's ports with the
interrupts held. The colors are two palettes of 16, each color one of
64: the background's (0-15) and the sprites' (16-31), the program's: the
start-up sets none (`sms_set_tms_palette()` gives both the TMS9918's
colors, the MSX's names). The start-up clears the VRAM and shows the
screen.

**screen**

| Name | What it is |
|------|------------|
| `SMS_TRANSPARENT`, `SMS_BLACK` ... `SMS_WHITE` | The 16 colors as `sms_set_tms_palette` sets both palettes (MSX names; `SMS_TRANSPARENT` is black) |
| `sms_set_tms_palette()` | Both palettes the TMS9918's 16 colors |
| `sms_get_rgb(r, g, b)` | A color of the 64 (each 0-3) |
| `sms_set_palette_color(i, rgb)`, `sms_set_palette(i, colors, n)` | Colors of the palettes from i (`SMS_PALETTE_BACKGROUND` 0, `SMS_PALETTE_SPRITES` 16) |
| `sms_set_border(c)` | The border's color: the sprites' palette's color c |
| `sms_set_screen_visible(on)` | The screen shown (the start's) or blank, when the VRAM may be written at any speed |
| `clear_screen()`, `scroll_up()` | Every cell tile 0; every cell up a row, the last tile 0 |
| `sms_get_frame_rate()` | The frames a second: 60, or 50 on a European machine (it waits for a line of the frame: a frame at most) |
| `sms_write_vram(a, v)`, `sms_read_vram(a)`, `sms_fill_vram(a, v, n)`, `sms_copy_to_vram(a, src, n)`, `sms_copy_from_vram(a, dst, n)`, `sms_set_vdp_register(r, v)`, `sms_hold_interrupts()`, `sms_release_interrupts()` | As the MSX's |
| `SMS_VRAM_TILES`, `SMS_VRAM_SPRITE_TILES`, `SMS_VRAM_NAMES`, `SMS_VRAM_SPRITES`, `COLUMNS`, `ROWS` | Where the tables are; the cells |

**tiles** — a tile is 8 x 8 pixels of 16 colors, 32 bytes (each line 4
bytes, the bits 0-3 of its pixels' colors), 448 of them (256 and on are
the sprites' too). A cell's name is its tile (0-511) and flags:
`sms_put_tile(x, y, 5 | SMS_TILE_FLIP_X)`.

| Name | What it does |
|------|--------------|
| `sms_set_tiles(first, data, n)` | n tiles from `first` |
| `sms_set_mono_tiles(first, data, n, ink, paper)` | n tiles of two colors from 8 bytes each (a font) |
| `sms_put_tile(x, y, tile)`, `sms_put_tiles(x, y, w, h, tiles)`, `sms_fill_tiles(x, y, w, h, tile)` | A cell; a rectangle from an array of names; a rectangle of one |
| `SMS_TILE_FLIP_X`, `SMS_TILE_FLIP_Y`, `SMS_TILE_SPRITE_PALETTE`, `SMS_TILE_IN_FRONT` | The flags: mirrored, upside down, the sprites' palette, in front of the sprites (but its color 0) |
| `sms_get_name_addr(x, y)` | A cell's name in VRAM (y 0-27) |
| `sms_set_background_scroll(x, y)` | The cells moved x pixels right, y up, wrapping round |
| `sms_set_left_column_hidden(hide)` | The left 8 pixels in the border's color (where tiles come in when scrolling sideways) |
| `sms_set_top_rows_fixed(fixed)`, `sms_set_right_columns_fixed(fixed)` | The top two rows not scrolled sideways (a status line); the right 8 columns not scrolled up and down |
| `sms_set_line_interrupt(n)`, `sms_is_line_interrupt()` | The interrupt every n lines too (0 none): the interrupt fn changes the scroll or the colors from a line on; in it, whether it was a line's |

**sprites** — 64 sprites of the sprites' palette (its color 0 shows
what is behind), each a tile (8 x 8) or two (8 x 16), magnified or not;
the lower number in front, at most eight on a line (the VDP leaves out
the ninth's line). Sprite tile n is tile 256 + n.

| Name | What it does |
|------|--------------|
| `sms_set_sprite_tiles(first, data, n)` | n sprite tiles (0-191) |
| `sms_set_sprite_size(size, magnified)` | `SMS_SPRITE_8X8` (the start's) or `SMS_SPRITE_8X16` (tile n above n + 1); magnified, each pixel 2 x 2 |
| `sms_put_sprite_plane(s, x, y, n)` | Sprite plane s (0-63) at (x, y) with sprite tile n |
| `sms_move_sprite_plane(s, x, y)`, `sms_set_sprite_plane_tile(s, n)` | Its place, its tile |
| `sms_hide_sprite_plane(s)`, `sms_hide_all_sprite_planes()` | Hidden until put or moved again |
| `sms_is_sprite_collision()` | Whether two sprites' pixels met in the last frame drawn |

The sprites of the common names are images made of the planes, as the
MSX's: an `SmsImage` is `w` x `h` pieces of the size set, its sprite
tiles from `tile` on (by rows; two a piece at 8 x 16) and their bytes at
`data` (`sms_load_image`); `sms_set_sprite_image`, `sms_set_sprite_pos`
(its pieces past the right edge not shown), `sms_show_sprite`,
`sms_hide_sprite`, `sms_update_sprites()`, `sms_set_sprites_no_turns()`.
At the start the 64 planes are on line 0 (the VRAM cleared), so the
first turn may start at sprite 1: `sms_hide_all_sprite_planes()` first
avoids it. One sprite of 2 x 2 pieces costs about 4 300 T-states a
frame.

**text** — the common `print`, `print_char`, `print_num`,
`print_digits`, `print_hex`, `print_tall`, `print_big`, `set_cursor_pos`,
`set_scroll`, `set_font` and `get_char_gfx`. The characters are tiles
32-127, made the first time one is printed from RIDE51's 8 x 8 font
or `set_font`'s, in `sms_set_ink`'s and `sms_set_paper`'s
colors (white on color 0 at the start; changing either makes the 96 tiles
again; the paper is also tile 0's, the cleared cells'). Tall and big
characters are tiles from 128 (`SMS_BIG_TEXT_TILES`), each made the first
time it is printed so (2 tiles a tall one, 4 a big one) and kept; when
the 128 are taken they are taken again from the first.

**pads**

| Name | What it does |
|------|--------------|
| `sms_get_pad(n)` | Pad 1 or 2's buttons down: `SMS_PAD_UP`, `SMS_PAD_DOWN`, `SMS_PAD_LEFT`, `SMS_PAD_RIGHT`, `SMS_PAD_BUTTON_1`, `SMS_PAD_BUTTON_2` |
| `sms_is_pause_pressed()` | Whether the pause button was pressed since the last call |
| `sms_is_reset_down()` | Whether the reset button is down (the Master System II has none) |

**psg** — the SN76489: three tone channels (`SMS_PSG_0`-`SMS_PSG_2`) and the
noise (`SMS_PSG_NOISE`), each with a volume 0-15; `sms_psg_set_tone`,
`sms_psg_set_note`, `sms_psg_set_volume`, `sms_psg_play`, `sms_psg_is_playing`,
`sms_psg_stop`, `sms_psg_stop_all` and `sms_psg_update` as the AY's;
`sms_psg_set_noise(kind, rate)` (`SMS_PSG_NOISE_PERIODIC` or `_WHITE`;
`SMS_PSG_NOISE_HIGH`, `_MEDIUM`, `_LOW` or `_TONE_2`). A tone's period has 10
bits: notes under A2 sound an octave up. Tunes keep their tempo at 60 Hz.

Not yet on the Master System: the 224-line mode, the line interrupt.

## Game Gear

The Game Gear's library is the Master System's (**screen**, **tiles**,
**sprites**, **text**, **pads**, **psg**), each name with `gg_` for
`sms_` (`GG_` for `SMS_`, `GgImage` for `SmsImage`), on the LCD: a
window of 20 x 18 cells (160 x 144 pixels) of the VDP's 32 x 28. Cells,
text and sprites are the LCD's: cell (0, 0) is its top left (the names'
(6, 3), `gg_get_name_addr` wrapping round), a sprite at (0, 0) its top
left pixel (a sprite's x is a byte: 250 is 6 pixels left of the LCD);
clearing, scrolling and text are the LCD's rows only. What differs:

| Name | What it does |
|------|--------------|
| `gg_get_rgb(r, g, b)` | A color of the 4096 (each 0-15) |
| `gg_set_palette_color(i, rgb)`, `gg_set_palette(i, colors, n)` | Colors of the palettes from i, two bytes each (`colors` words) |
| `gg_set_tms_palette()` | Both palettes the TMS9918's 16 colors |
| `GG_SCREEN_W`, `GG_SCREEN_H`, `GG_COLUMNS`, `GG_ROWS` | 160, 144, 20, 18 |
| `gg_get_frame_rate()` | 60: every Game Gear |
| `gg_get_pad()` | The pad's buttons down: `GG_PAD_UP` ... `GG_PAD_BUTTON_2` |
| `gg_is_start_down()` | Whether Start is down |
| `gg_is_export()` | Whether the machine is an export one (else Japanese) |
| `gg_psg_set_stereo(left, right)` | The channels each side plays (bits `1 << GG_PSG_0` ... `1 << GG_PSG_NOISE`; all on both at the start) |

It has no border (`set_border`: the LCD shows none), no pause button
(Start is read, not an interrupt) and one pad. `gg_set_tms_palette()`
gives both palettes the TMS9918's colors in 12 bits (`GG_BLACK`...); the
start-up sets none.

## SG-1000

The SG-1000's library (`sg/`, the SC-3000's too) has **screen**,
**graphics**, **text**, **sprites**, **tiles**, **pads**, **psg** and, on the
SC-3000, **keys**. Its screen, graphics, text, sprites and tiles are the
TMS9918's, the MSX's own (`tms_` names, [MSX](#msx)) in modes 0-3 (the
program's: `SG_SCREEN`, as `MSX_SCREEN`); the machine has no font, so the
text is RIDE51's 8 x 8 one, put in the VRAM in modes 0 and 1 the first
time a character is printed after a mode is set (a program that writes
the names itself sets a font with `tms_set_font`). What differs:

| Name | What it does |
|------|--------------|
| `SG_VDP_DATA`, `SG_VDP_CONTROL` | The VDP's ports, BEh and BFh |
| `sg_get_frame_rate()` | The frames a second, measured: 60, or 50 on a PAL SC-3000 (two frames at most) |
| `sg_is_sprite_collision()` | Whether two sprites' pixels met in the last frame drawn |
| `sg_get_pad(n)` | Pad 1 or 2's buttons down: `SG_PAD_UP` ... `SG_PAD_BUTTON_2` (the SC-3000's through its keyboard's row 7) |
| `sg_is_pause_pressed()` | Whether the pause button (the SC-3000's RESET key) was pressed since the last call |
| `sg_psg_...` | The PSG, as the Master System's `sms_psg_...` |
| `sg_is_key_down(k)`, `sg_is_any_key_down()`, `sg_get_key_down()`, `sg_wait_key()` | The SC-3000's keys (`SG_KEY_A` ... `SG_KEY_SHIFT`, `SG_KEY_ENTER` its CR) |

The common **keys** are the SC-3000's; **input** reads the pads on both
(`read_pad_1`, `read_pad_2`). With 1 KB of RAM (2 KB on the SC-3000) a
program keeps its variables few: the stack shares that room.

## ColecoVision

The ColecoVision's library (`coleco/`) has **screen**, **graphics**,
**text**, **sprites**, **tiles**, **controllers**, **psg** and **ay**. Its
screen, graphics, text, sprites and tiles are the TMS9918's, as the SG-1000's (modes 0-3,
`COLECO_SCREEN`; the library's font, not the BIOS's). The VDP's interrupt
is the NMI, which DI cannot hold: `tms_hold_interrupts` holds it by a count
(nested calls too) and `tms_release_interrupts` takes a frame that came
meanwhile. What differs:

| Name | What it does |
|------|--------------|
| `COLECO_VDP_DATA`, `COLECO_VDP_CONTROL` | The VDP's ports, BEh and BFh |
| `coleco_get_frame_rate()` | The frames a second, measured: 60, or 50 on a PAL ColecoVision (two frames at most) |
| `coleco_is_sprite_collision()` | Whether two sprites' pixels met in the last frame drawn |
| `coleco_get_controller(n)` | Controller 1 or 2's stick and buttons down: `COLECO_STICK_UP` ... `COLECO_BUTTON_LEFT`, `COLECO_BUTTON_RIGHT` |
| `coleco_get_keypad(n)` | The key held on controller 1 or 2's keypad: 0-9, `COLECO_KEY_STAR`, `COLECO_KEY_HASH`; `COLECO_KEY_NONE` |
| `coleco_psg_...` | The PSG (port FFh), as the Master System's `sms_psg_...` |
| `coleco_ay_...` | The Super Game Module's AY (ports 50h, 51h), as the MSX's `msx_ay_...`; silent without the module |

It has no keyboard (the common **keys** is an error); **input** reads the
sticks and buttons (`read_joystick_1`, `read_joystick_2`). With 1 KB of RAM
a program keeps its variables few: the stack shares that room.

## NES

The NES's library (`nes/`) has **screen**, **tiles**, **text**,
**sprites**, **pads** and **apu**. The screen is 32 x 30 cells of tiles in
4 background palettes (each 2 x 2 cells one, the attributes); the
palettes are the program's (the start-up sets none). The
PPU's memory can be written only while it does not draw: the library puts
what it writes in a queue that the NMI writes in the next frame's blank,
waiting for frames while it is full (writes that follow one another,
as text's characters, go in one entry); with the screen blank
(`nes_set_screen_visible(false)`) or the queue off
(`nes_set_vram_queue(false)`) it writes at once, any amount (load the
tiles so, then show the screen). Not from the interrupt fn.

| Name | What it does |
|------|--------------|
| `nes_get_tv_system()`, `nes_get_frame_rate()` | `NES_NTSC`, `NES_PAL` or `NES_DENDY`, measured the first time (two frames at most); 60 or 50 |
| `nes_set_screen_visible(on)`, `nes_set_vram_queue(on)`, `nes_is_vram_direct()` | The screen shown or blank; the queue on or off; whether writes go at once |
| `nes_fill_vram(a, v, n)`, `nes_copy_to_vram(a, src, n, down)`, `nes_write_vram(a, v)` | The PPU's memory written (down a column: 32 bytes on) |
| `nes_set_palette_color(i, c)`, `nes_set_palette(i, colors, n)` | Palette colors (0-15 the background's, 16-31 the sprites'), the NES's 0-63 |
| `nes_get_name_addr(x, y)`, `nes_set_attribute(x, y, p)`, `nes_clear_screen()`, `nes_scroll_up()`, `nes_set_background_scroll(x, y)` | Cells, their palettes, the scroll |
| `nes_set_tiles(first, data, n)`, `nes_set_mono_tiles(first, data, n, ink, paper)` | Tiles of 16 bytes, or of 8 (one bit a pixel) in two colors |
| `nes_put_tile(x, y, t)`, `nes_put_tiles(x, y, w, h, tiles)`, `nes_fill_tiles(...)`, `nes_put_tile_column(...)` | Tiles in the cells |
| `nes_set_ink(c)`, `nes_set_paper(c)`, `nes_print...`, `nes_print_tall`, `nes_print_big` | Text: 32 x 28 cells (the rows a TV shows), in one ink at a time |
| `nes_put_oam_sprite(s, x, y, n, a)`, `nes_move_oam_sprite`, `nes_hide_oam_sprite`, `nes_set_sprite_tiles`, `nes_set_sprite_size` | The 64 hardware sprites (`nes_oam`, sent by DMA each frame) |
| `nes_load_image`, `nes_set_sprite_image`, `nes_set_sprite_pos`, `nes_show_sprite`, `nes_update_sprites` | Images of several sprites (`NesImage`), taking turns where a line has more than 8 |
| `nes_is_sprite_0_hit()` | Whether sprite 0 met the background in the last frame |
| `nes_get_pad(n)` | Pad 1 or 2's buttons down: `NES_PAD_UP` ... `NES_PAD_START` |
| `nes_apu_play_sample(data, n, rate, again)`, `nes_apu_stop_sample()`, `nes_apu_is_sample_playing()` | The DMC: a sample of 1-bit deltas, n bytes (16k + 1) from a const declared `align 64` (placed from C000h, where the DMC reads), rate 0-15 |
| `nes_apu_...` | The APU: tones, notes, volumes, the pulses' duty, the noise, tunes (an NTSC NES's periods, the same pitch and tempo on a PAL NES or a Dendy) |

The common layer's screen is the 224 lines a TV shows; it has no
**graphics** (no bitmap) and no **keys**; **input** reads the pads
(`read_pad_1`, `read_pad_2`) and **sound** plays the two pulses and the
triangle.

## SNES

The SNES's library (`snes/`) has **screen**, **tiles**, **text**,
**sprites**, **pads**, **apu** and **mode7**. The screen starts in mode 1:
its first background, 32 x 28 cells of tiles of 16 colors in 8 palettes,
and 128 sprites over it; the other modes, backgrounds and layers by the
program. The VRAM and the CGRAM are written as the NES's: through a queue
the NMI writes in the next frame's blank, or at once with the screen in
forced blank (`snes_set_screen_visible(false)`) or the queue off. Not
from the interrupt fn.

| Name | What it does |
|------|--------------|
| `snes_set_screen_visible(on)`, `snes_set_brightness(b)`, `snes_set_vram_queue(on)`, `snes_is_vram_direct()` | The screen shown or in forced blank; its brightness (0-15); the queue |
| `snes_fill_vram(a, v, n)`, `snes_copy_to_vram(a, src, n, down)`, `snes_write_vram(a, v)`, `snes_copy_bytes_to_vram(a, src, n, high)` | The VRAM by words (down a column: 32 on), or only their low or high bytes |
| `snes_get_rgb(r, g, b)`, `snes_set_palette_color(i, c)`, `snes_set_palette(i, colors, n)` | CGRAM colors of 15 bits (0-127 the backgrounds', 128-255 the sprites') |
| `snes_set_mode(m)`, `snes_set_bg_map(bg, a, size)`, `snes_set_bg_tile_base(bg, a)`, `snes_set_bg_tile_size(bg, large)`, `snes_set_bg3_in_front(on)` | Modes 0-7 and each background's map and tiles |
| `snes_set_mosaic(size, layers)` | The backgrounds drawn in blocks of 1-16 pixels a side |
| `snes_set_bg_scroll(bg, x, y)`, `snes_set_main_layers(l)`, `snes_set_sub_layers(l)` | A background's scroll (the NMI's); the layers on the main and sub screens |
| `snes_put_bg_map(...)`, `snes_put_bg_row(...)`, `snes_put_bg_column(...)`, `snes_get_bg_cell_addr(bg, x, y)` | A background's cells: a rectangle, the row or column that comes in as it scrolls |
| `snes_set_tiles(first, data, n)`, `snes_set_mono_tiles(...)`, `snes_get_cell(t, p, flags)`, `snes_put_tile(x, y, cell)`, `snes_put_tiles(...)`, `snes_fill_tiles(...)` | Tiles of 32 bytes (or one bit a pixel) and BG1's cells |
| `snes_set_color_math(layers, mode)`, `snes_set_fixed_color(c)` | Color math: the fixed color or the sub screen added to the layers or taken |
| `snes_set_window(w, left, right)`, `snes_set_layer_windows(...)`, `snes_set_main_window_layers(l)`, `snes_set_sub_window_layers(l)`, `snes_set_color_window(...)` | The two windows and what they hide |
| `snes_set_hdma(ch, reg, mode, table)`, `snes_start_hdma(ch)`, `snes_stop_hdma(ch)` | HDMA on channels 2-7: a register written each line from a table |
| `snes_set_mode7_tiles(first, data, n)`, `snes_put_mode7_map(x, y, w, h, cells)`, `snes_put_mode7_cell(x, y, t)` | Mode 7: 256 tiles of 64 bytes (a byte a pixel), a map of 128 x 128 cells |
| `snes_set_mode7_rotation(angle, scale)`, `snes_set_mode7_matrix(a, b, c, d)`, `snes_set_mode7_center(x, y)`, `snes_set_mode7_scroll(x, y)`, `snes_set_mode7_outside(flags)` | Mode 7's matrix (turned and scaled: 32 one to one), its center and scroll (the NMI's), what shows past the map |
| `snes_print...`, `snes_set_ink(c)`, `snes_print_tall`, `snes_print_big` | Text: 32 x 28 cells |
| `snes_put_oam_sprite(s, x, y, n, a)`, `snes_move_oam_sprite`, `snes_hide_oam_sprite`, `snes_set_sprite_tiles` | The 128 hardware sprites (`snes_oam`, sent by DMA each frame) |
| `snes_load_image`, `snes_set_sprite_image`, `snes_set_sprite_pos`, `snes_show_sprite`, `snes_update_sprites` | Images of several sprites (`SnesImage`) |
| `snes_get_pad(n)` | Pad 1 or 2's 12 buttons: `SNES_PAD_...` |
| `snes_apu_...` | The S-DSP's voices through RIDE51's driver: notes, pitches, volumes, samples, tunes |

In mode 7 BG1 is the map, turned and scaled about the center: a screen
pixel (x, y) shows the map's pixel (a(x + h - cx) + b(y + v - cy) + cx,
c(x + h - cx) + d(y + v - cy) + cy), the matrix in 8.8 fixed point. The
map's cells are the VRAM's first 16 K words' low bytes and the tiles
their high ones, so text and mode 1's tiles do not share the screen
with it. The common layer's screen is mode 1's; **input** reads the pads
and **sound** plays the S-DSP's voices.

## C64

The C64's library (`c64/`) has **screen**, **chars**, **tiles**, **sprites**,
**joysticks**, **keys**, **sid**, **text** and **graphics**. Its registers
have the names of *Mapping the Commodore 64* (`C64_SCROLY`,
`C64_EXTCOL`...), its colors `C64_BLACK` to `C64_LIGHT_GREY`. The screen
is 40 x 25 cells of characters, each in its own color (the color RAM);
RIDE51's font is in characters 32-127, the others the program's.

The screen mode the program starts in is `C64_SCREEN` (Project settings ▸
Build ▸ Platform, Screen mode): 0 text (the default), 1 multicolor text,
2 extended color text, 3 the bitmap, 320 x 200 pixels, each cell's 1s in
its own color and its 0s in another; 4 the multicolor bitmap, 160 x 200
pixels twice as wide, each in one of 4 pens: 0 the background, 1-3 a
cell's own colors (`c64_set_pen_color`; white, red and cyan at the start).
On a bitmap, text is drawn into it (each cell printed in the color set
over the paper, `c64_set_background`; on the multicolor one 20 columns,
the characters in pen 1, the color set) and **graphics** draws there (in
the pen, `c64_set_pen`, on the multicolor one). A program that changes
between them as it runs (`c64_set_mode`) has them all compiled in (Also
text, Also bitmap, Also multicolor bitmap); `C64_BITMAP_W` and
`C64_TEXT_COLUMNS` then follow the mode (the common layer's
`get_screen_w()` and `get_columns()`).

| Name | What it does |
|------|--------------|
| `c64_set_border(c)`, `c64_set_background(c)`, `c64_set_background_color(i, c)` | The border's and the background's colors (1-3: the multicolor and extended modes') |
| `c64_set_mode(m)`, `c64_set_screen_visible(on)` | `C64_MODE_TEXT`, `_MULTICOLOR_TEXT`, `_EXTENDED_TEXT`, `_BITMAP`, `_MULTICOLOR_BITMAP`; the screen shown or blank |
| `c64_set_fine_scroll(x, y)`, `c64_set_38_columns(on)`, `c64_set_24_rows(on)` | The fine scroll (0-7) and the narrower screen it needs |
| `c64_get_raster()`, `c64_wait_raster(line)` | The line the VIC-II draws |
| `c64_set_raster_splits(lines, n)`, `c64_raster_split` | The interrupt fn at up to 8 lines too, which one now (0 the frame's) |
| `c64_get_tv_system()`, `c64_get_frame_rate()` | `C64_PAL` or `C64_NTSC`, measured the first time; 50 or 60 |
| `c64_clear_screen()`, `c64_scroll_up()`, `c64_clear_bitmap()` | The screen cleared or moved up a row |
| `c64_set_color(c)`, `c64_set_chars(first, data, n)`, `c64_copy_rom_chars(lower)` | The color cells are given; characters of 8 bytes; the ROM's characters (upper case and graphics, or lower case) |
| `c64_put_char(x, y, c)`, `c64_get_char(x, y)`, `c64_put_chars(...)`, `c64_fill_chars(...)`, `c64_put_char_column(...)` | Characters in the cells, in the color set |
| `c64_set_cell_color(x, y, c)`, `c64_fill_cell_colors(...)` | A cell's color alone |
| `c64_set_tiles(first, tiles, colors, n)` | Tiles (text modes 0 and 1): characters with each its color, which the cells showing it take (8-15: multicolor) |
| `c64_put_tile(x, y, t)`, `c64_put_tiles(...)`, `c64_fill_tiles(...)` | Tiles in the cells, each in its color |
| `c64_set_shape(block, data)`, `c64_set_shapes(block, data, n)` | MOBs' shapes: 63 bytes (24 x 21) in a block of 64 |
| `c64_put_mob(s, x, y, block, c)`, `c64_move_mob`, `c64_set_mob_shape`, `c64_set_mob_color`, `c64_show_mob` | The 8 MOBs at the VIC-II's coordinates (the screen from `C64_MOB_LEFT`, `C64_MOB_TOP`) |
| `c64_set_mob_multicolor`, `c64_set_mob_colors(c01, c11)`, `c64_set_mob_expand`, `c64_set_mob_behind` | Multicolor (its two shared colors), twice as wide or tall, behind the characters |
| `c64_get_mob_collisions()`, `c64_get_mob_background_collisions()` | The MOBs that met another, or the characters, since the last read |
| `c64_load_image`, `c64_set_sprite_image`, `c64_set_sprite_pos`, `c64_show_sprite`, `c64_update_sprites` | Images of several MOBs (`C64Image`), taking turns while the MOBs are too few |
| `c64_get_joystick(n)` | Joystick 1 or 2: `C64_JOY_UP` ... `C64_JOY_FIRE` |
| `c64_is_key_down(k)`, `c64_get_key_down()`, `c64_wait_key()` | The keyboard: `C64_KEY_A`... |
| `c64_sid_...` | The SID: frequencies, notes, volumes (the sustain level), waveforms, the pulse's width, envelopes, the filter, tunes (a PAL C64's frequencies, the same pitch and tempo on an NTSC one) |
| `c64_set_ink(c)`, `c64_set_paper(c)`, `c64_print...`, `c64_print_tall`, `c64_print_big` | Text: 40 x 25 cells, each its ink |
| `c64_print_px(x, y, s)`, `c64_print_px_xor` | Text at any pixel of the bitmap |
| `c64_set_draw_mode(m)`, `c64_draw_pixel`, `c64_get_pixel`, `c64_draw_line`, `c64_draw_rect`, `c64_fill_rect`, `c64_draw_circle` | The bitmap's points, lines, rectangles and circles: set, cleared or XORed (`C64_DRAW_SET`, `_RESET`, `_XOR`) |
| `c64_set_pen(p)`, `c64_get_pen(x, y)`, `c64_set_pen_color(p, c)` | The multicolor bitmap's pen (0-3) drawn with, a point's, a pen's color |
| `c64_draw_or`, `c64_draw_xor`, `c64_draw_mask`, `c64_save_rect`, `c64_restore_rect` | Graphics at any pixel, rectangles of the bitmap kept and put back |

The common layer's screen is 320 x 200 (`ScreenX` a word; the multicolor
bitmap's 160 x 200, the sprites' x doubled); **graphics** needs a bitmap
(`C64_SCREEN` 3 or 4); **input** reads joystick 2 for player 1 and
joystick 1 for player 2, and **sound** plays the SID's three voices.
`imgconv c64` makes the images' shapes (from block 64, D000h): one color a
hires MOB, more a multicolor one, two of its colors those all the images
share (`X_SPRITE_COLORS`, for `c64_set_mob_colors`). With `--screen-mode 3`
or `--screen-mode 4` it makes a graphic of the bitmap instead, for
`c64_draw_mask` and its kin: `X_DATA` (a mask's byte before each when it has transparent
pixels), `X_W` its bytes a line, `X_H`, `X_MASKED`; in the multicolor
bitmap black is pen 0 and its three other colors, the most used first,
pens 1-3 (`X_PENS`, for `c64_set_pen_color`). With `--tiles` it makes
characters with their colors for `c64_set_tiles`, and `X_TILE_COLORS` the
background colors they share (multicolor text: `c64_set_background` and
`c64_set_background_color(1, 2)`); a scroll moves the cells and between
them `c64_set_fine_scroll`.

## ZX81

The ZX81's library (`zx81/`) has **screen**, **text**, **keys** and
**graphics**. The screen is the display file's 32 x 24 cells, each one of
the ROM's 64 characters (white on black with 128 added); a cell's four
quarters, its block characters, are **graphics**' pixels, 64 x 48. In
SLOW mode (the start's) the ROM draws the screen and the program runs
while it draws the margins; in FAST mode the program has the whole of the
processor and nothing is shown. IX and IY are the ROM's: the library and
the program's asm leave them alone.

| Name | What it does |
|------|--------------|
| `zx81_fast()`, `zx81_slow()`, `zx81_is_slow()` | FAST mode (no screen, no frames for `halt()` and the interrupt fn) or SLOW |
| `zx81_get_cell_addr(x, y)`, `zx81_put_char(x, y, c)`, `zx81_get_char(x, y)` | A cell of the display file; a character as the ZX81 codes it |
| `zx81_clear_screen()`, `zx81_clear_rect(x, y, w, h)`, `zx81_fill_chars(x, y, w, h, c)`, `zx81_scroll_up()` | The cells cleared, filled or moved up a row |
| `zx81_char_of(c)`, `zx81_get_char_gfx(c)` | An ASCII character as the ZX81's code (small letters as capitals, `` ` `` as £, the rest ?); its 8 bytes in the ROM |
| `zx81_set_inverse(on)`, `zx81_print...`, `zx81_set_cursor_pos(x, y)`, `zx81_set_scroll(on)` | Text at the cursor (the ROM's own, DF_CC), inverse or not |
| `zx81_is_key_down(k)`, `zx81_is_any_key_down()`, `zx81_get_key_down()`, `zx81_wait_key()` | The keyboard: `ZX81_KEY_A`..., `ZX81_KEY_NEWLINE`, `ZX81_KEY_DOT` |
| `zx81_set_draw_mode(m)`, `zx81_draw_pixel`, `zx81_get_pixel`, `zx81_draw_line`, `zx81_draw_rect`, `zx81_fill_rect`, `zx81_draw_circle` | The block pixels' points, lines, rectangles and circles: set, cleared or XORed (`ZX81_DRAW_SET`, `_RESET`, `_XOR`) |
| `zx81_draw_or`, `zx81_draw_xor`, `zx81_draw_mask`, `zx81_save_rect`, `zx81_restore_rect` | Graphics at any pixel (8 pixels a byte), rectangles of pixels kept and put back |

The common layer's screen is 64 x 48 and its text 32 x 24 (no
`set_font`, `print_tall`, `print_big` or `print_px`: the ROM's characters
alone); **input** reads the keys for player 1 and the cursor keys (5 8 7
6, 0) for player 2. The ZX81 has no **sound** and no **sprites**, and
`imgconv` makes nothing for it.

## Atari

The Atari's library (`atari/`) has **screen**, **chars**, **text**,
**joysticks**, **keys**, **pokey**, **sprites** and **graphics**. Its
registers have their usual names (`ATARI_DMACTL`, `ATARI_COLPF2`...); a
color is a hue and a luminance (`atari_get_color`), with names
`ATARI_BLACK`, `ATARI_WHITE`, `ATARI_BLUE`... RIDE51's font is in
characters 32-127, inverse with bit 7. The start-up leaves the colors as
the OS left them (blue background, light blue characters, black border).

The screen mode the program starts in is `ATARI_SCREEN` (Project
settings ▸ Build ▸ Platform, Screen mode): 0 text (the default), 40 x 24
characters in one color: the ink is the luminance of COLPF1 on the
background's hue; 1 tiles, 40 x 24 characters of 4 x 8 pixels twice as
wide, each in one of 4 pens (0 the background, 1-3 COLPF0-2; a cell's
bit 7 makes pen 3 COLPF3), each row tiles or text (`atari_set_row_mode`);
2 the bitmap, 320 x 192 pixels in that color; 3 the
multicolor bitmap, 160 x 192 pixels twice as wide, each in one of 4
pens: 0 the background, 1-3 COLPF0-2 (`atari_set_pen_color`). On a
bitmap, text is drawn into it (on the multicolor one 20 columns, the
characters in pen 1, the ink its color) and **graphics** draws there (in
the pen, `atari_set_pen`, on the multicolor one). A program that changes
between them as it runs (`atari_set_mode`) has them all compiled in
(Also text, Also tiles, Also bitmap, Also multicolor bitmap);
`ATARI_BITMAP_W` and `ATARI_TEXT_COLUMNS` then follow the mode.

With the tiles the program's characters are its tiles: there is no fixed
font. Each letter printed takes a character the first time and keeps it
(64-127 at the start: `atari_set_text_chars` moves them; the tiles have
the rest). On a text row a letter is as in mode 0; on a row of tiles it
is in pen 2 (the ink, COLPF1), two cells wide, or one cell, its pixels'
pairs one, with Narrow text on tiles (`ATARI_NARROW_TEXT`).

| Name | What it does |
|------|--------------|
| `atari_set_border(c)`, `atari_set_background(c)`, `atari_set_color(c)`, `atari_set_playfield_color(i, c)` | The border's, the background's and the characters' colors; COLPF0-3 |
| `atari_set_mode(m)`, `atari_set_pen_color(p, c)` | `ATARI_MODE_TEXT`, `_TILES`, `_BITMAP`, `_MULTICOLOR_BITMAP`; a pen's color |
| `atari_set_row_mode(y, m)`, `atari_get_row_mode(y)`, `atari_set_text_chars(first, n)` | A row of the tiles' screen: `ATARI_ROW_TEXT` or `ATARI_ROW_TILES`; the characters the text takes |
| `atari_set_dmactl(v)`, `atari_set_screen_visible(on)` | ANTIC's DMA; the screen shown or blank |
| `atari_get_line()`, `atari_wait_line_end()` | The line ANTIC draws (VCOUNT, in pairs); the end of the line (WSYNC) |
| `atari_set_row_flags(y, flags)`, `atari_dli` | A row's (a bitmap's line's) display list flags: `ATARI_ROW_INTERRUPT` (the interrupt fn at its end, `atari_dli` counting from 0 at the vertical blank), `ATARI_ROW_HSCROLL`, `ATARI_ROW_VSCROLL` |
| `atari_set_fine_scroll(x, y)` | HSCROL and VSCROL |
| `atari_get_tv_system()`, `atari_get_frame_rate()` | `ATARI_PAL_TV` or `ATARI_NTSC_TV`; 50 or 60 |
| `atari_clear_screen()`, `atari_scroll_up()` | The screen cleared, moved up a row |
| `atari_set_chars(first, data, n)`, `atari_copy_rom_chars()` | Characters' shapes (8 bytes each); the OS ROM's set instead of RIDE51's |
| `atari_put_char(x, y, c)`, `atari_get_char(x, y)`, `atari_put_chars`, `atari_fill_chars`, `atari_put_char_column` | The screen's cells |
| `atari_set_ink(c)`, `atari_set_paper(c)`, `atari_print...`, `atari_print_tall`, `atari_print_big` | Text at the cursor; twice as tall, or as tall and wide (characters 1-31) |
| `atari_get_joystick(n)` | Joystick 1 or 2: `ATARI_JOY_UP`, `_DOWN`, `_LEFT`, `_RIGHT`, `_FIRE` |
| `atari_is_key_down(k)`, `atari_is_any_key_down()`, `atari_get_key_down()`, `atari_wait_key()` | The keyboard (`ATARI_KEY_A`..., the last key POKEY saw) and the console keys (`ATARI_KEY_START`, `_SELECT`, `_OPTION`) |
| `atari_pokey_set_note(ch, n)`, `atari_pokey_set_volume(ch, v)`, `atari_pokey_set_distortion(ch, d)`, `atari_pokey_play(ch, tune)`, `atari_pokey_update()` | POKEY's channels 0-2 (pure tones, or `ATARI_POKEY_NOISE`, `_BUZZ`) and tunes |
| `atari_pokey_set_channel(ch, audf, audc)` | Any channel (0-3) set as its registers |
| `atari_put_player(p, x, line, data, h, c)`, `atari_set_player_x`, `atari_set_player_color`, `atari_set_player_width`, `atari_set_player_lines`, `atari_clear_player` | The four players: 8 pixels wide (each two of the screen's), any height |
| `atari_set_missile_x`, `atari_set_missile_lines`, `atari_set_missile_widths`, `atari_set_priority(v)` | The missiles; what is in front of what (PRIOR) |
| `atari_get_player_collisions(p)`, `atari_get_player_playfield_collisions(p)`, `atari_get_missile_collisions(m)`, `atari_get_missile_playfield_collisions(m)`, `atari_clear_collisions()` | GTIA's collisions |
| `atari_set_sprite_image(s, img)`, `atari_set_sprite_pos(s, x, y)`, `atari_show_sprite(s)`, `atari_update_sprites()` | Sprites of `AtariImage`s: 16 pixels of an image are a player, more players side by side; while too few, in turns |
| `atari_print_px(x, y, s)`, `atari_print_px_xor` | Text at any pixel of the bitmap |
| `atari_set_draw_mode(m)`, `atari_draw_pixel`, `atari_get_pixel`, `atari_draw_line`, `atari_draw_rect`, `atari_fill_rect`, `atari_draw_circle` | The bitmap's points, lines, rectangles and circles: set, cleared or XORed (`ATARI_DRAW_SET`, `_RESET`, `_XOR`) |
| `atari_set_pen(p)`, `atari_get_pen(x, y)` | The multicolor bitmap's pen (0-3) drawn with, a point's |
| `atari_draw_or`, `atari_draw_xor`, `atari_draw_mask`, `atari_save_rect`, `atari_restore_rect` | Graphics at any pixel, rectangles of the bitmap kept and put back |

The common layer's screen is 320 x 192 (`ScreenX` a word; the
multicolor bitmap's 160 x 192, the sprites' x doubled) and its text
40 x 24; **graphics** needs a bitmap (`ATARI_SCREEN` 2 or 3); **input**
reads joystick 1 for player 1 and joystick 2 for player 2; **sound**
plays on POKEY; **sprites** are players. `imgconv atari` makes images of
players: 8 pixels a player, of one color (the image's most used, each
pixel GTIA's nearest). With `--tiles` it makes tiles for the tiles'
screen: characters of 8 x 8 pixels of the image (a pair one), in 4 pens
all share, `X_TILE_COLORS` for `atari_set_pen_color`, loaded with
`atari_set_chars`. With `--screen-mode 2` or `--screen-mode 3` it
makes a graphic of the bitmap instead, as the C64's: `X_DATA`, `X_W`,
`X_H`, `X_MASKED`, and on the multicolor bitmap `X_PENS` for
`atari_set_pen_color`.

## Game Boy

The Game Boy's library (`gb/`) has **screen**, **tiles**, **text**,
**sprites**, **pads** and **apu**. The screen is 20 x 18 cells of a map of
32 x 32 (the scroll moves the view), the window over it with a map of
its own; the colors are four shades or, on the Color, 8 palettes of 4
colors for the background and 8 for the sprites. They are the program's:
the boot ROM leaves the shades white and black and the Color's
background white, so a program sets them first (`gb_set_grays()`: white
to black on both). The VRAM can be written only while the PPU does not draw: each
byte waits for that, the VBlank's interrupt held meanwhile (the start-up's
handler, coming then, runs after the byte). With the screen off
(`gb_set_screen_visible(false)`) nothing waits: load the tiles so, then
show it. The background's tiles 0-127 are its own, 128-255 shared with
the sprites' 128-255; the sprites' 0-127 are theirs.

| Name | What it does |
|------|--------------|
| `gb_get_model()`, `gb_is_color()` | `GB_DMG`, `GB_POCKET` or `GB_COLOR` (the boot ROM's A); whether it is a Color |
| `gb_set_screen_visible(on)`, `gb_is_screen_visible()`, `gb_set_lcdc_bits(mask, on)` | The screen shown or off (turned off in the blank); LCDC's bits |
| `gb_write_vram(a, v)`, `gb_read_vram(a)`, `gb_fill_vram(a, v, n)`, `gb_copy_to_vram(a, src, n)`, `gb_copy_from_vram(a, dst, n)`, `gb_set_vram_bank(b)` | The VRAM a byte at a time when the PPU lets it; the Color's bank |
| `gb_set_grays()` | The shades white to black, and the Color's first palettes so |
| `gb_set_shades(s)`, `gb_set_sprite_shades(p, s)` | The background's and the two sprite palettes' shades (`GB_WHITE` ... `GB_BLACK`, 2 bits each) |
| `gb_get_rgb(r, g, b)`, `gb_set_palette(first, colors, n)` | The Color's colors (0-31 each), 0-31 the background's, 32-63 the sprites' |
| `gb_get_name_addr(x, y)`, `gb_get_window_name_addr(x, y)`, `gb_clear_screen()`, `gb_scroll_up()`, `gb_set_background_scroll(x, y)`, `gb_set_window(x, y, on)` | Cells, the scroll, the window |
| `gb_set_tiles(first, data, n)`, `gb_set_sprite_tiles(first, data, n)`, `gb_set_mono_tiles(first, data, n, ink, paper)`, `gb_get_tile_addr(n)` | Tiles of 16 bytes, or of 8 (one bit a pixel) in two colors |
| `gb_put_tile(x, y, t)`, `gb_put_tiles(x, y, w, h, tiles)`, `gb_fill_tiles(...)`, `gb_put_window_tiles(...)`, `gb_fill_window_tiles(...)` | Tiles in the map's cells or the window's |
| `gb_set_attribute(x, y, a)`, `gb_set_attributes(x, y, w, h, a)` | The Color's cell attributes: palette, flips, bank, in front |
| `gb_set_ink(c)`, `gb_set_paper(c)`, `gb_print...`, `gb_print_tall`, `gb_print_big` | Text: 20 x 18 cells |
| `gb_put_oam_sprite(s, x, y, n, a)`, `gb_move_oam_sprite`, `gb_hide_oam_sprite`, `gb_set_sprite_size` | The 40 hardware sprites (`gb_oam`, sent by DMA each frame) |
| `gb_load_image`, `gb_set_sprite_image`, `gb_set_sprite_pos`, `gb_show_sprite`, `gb_update_sprites` | Images of several sprites (`GbImage`), taking turns while more than ten pieces are shown (the PPU has no flag for a line with too many) |
| `gb_get_pad()` | The buttons down: `GB_PAD_UP` ... `GB_PAD_START` |
| `gb_apu_...` | The APU: tones, notes, volumes, the pulses' duty, the wave's samples, the noise, tunes |

The common layer's screen is the 160 x 144 pixels; it has no
**graphics** (no bitmap) and no **keys**; **input** reads the pad
(`read_pad_1`: A is button 1) and **sound** plays the two pulses and the
wave. Sprite 0 is in front on the Color; on the others the one more to
the left is.

## The ROM

**rom** — the Spectrum's ROM routines. A program that imports it keeps
the ROM's interrupt (IM 1) and IY at the system variables: it has no
`interrupt fn`.

| Name | What it does |
|------|--------------|
| `zx_rom_putc(c)`, `zx_rom_print(s, n)`, `zx_rom_set_cursor_pos(x, y)`, `zx_rom_print_num(n)` | Text as PRINT writes it, with its control codes |
| `zx_rom_clear_screen()` | CLS |
| `zx_rom_set_border(c)` | BORDER |
| `zx_rom_beep(period, cycles)` | BEEP's routine |
| `zx_rom_get_key()` | As INKEY$, but each key once: the last key pressed since the last call, or 0 |
| `zx_rom_plot(x, y)` | PLOT |
| `zx_rom_load(addr, len)`, `zx_rom_save(addr, len)` | Bytes from and to tape |
