# imgconv manual

This manual describes imgconv 0.2.0, RIDE51's image converter: it makes
PNG images a machine's sprites, tiles and palette, as Z51 source. It is in
RIDE51's `tools/` folder, where a Z51 program's commands find it.

## Using it

A Z51 program runs it through `#include`, and the compiler keeps its
output until the image or imgconv changes:

```
import "sprites"
#include output "imgconv {machine} res/sprites"
#include output "imgconv {machine} res/logo.png --name TITLE"
```

In a RIDE51 project the images of its resources' folder are converted
this way when it builds, all in one run, each with its properties for the
target (the Project panel's Properties...), and the program takes them
all with `import "res"`: `res/ship.png` is `IMG_SHIP`.

On its own:

```
imgconv MACHINE FILE.png [--name NAME] [options] [FILE.png ...]
imgconv MACHINE FOLDER [options]
```

Several files are converted together, each with the options after it:
their patterns or tiles one after another, the C64's shared colors
reckoned over all of them.

`imgconv --version` prints its version.

| Argument | What it is |
|----------|------------|
| `MACHINE` | `zx48`, `zx128`, `cpc464`, `cpc6128`, `msx1`, `msx2`, `sms`, `gg`, `sg1000`, `sc3000`, `coleco`, `nes`, `c64`, `snes`, `atari` or `gb` (`{machine}` in a command; the ZX81 has no images: its graphics are characters) |
| `FILE.png` | One PNG: an `Image` named as its file (`logo.png` is `LOGO`), or `NAME` with `--name`, and its bytes `NAME_DATA` (on the MSX, also `NAME_COLORS`) |
| `FOLDER` | Its `.png` files, by name, each an image named as its file (`ship_1.png` is `SHIP_1`), their patterns or tiles one after another |
| `--cell WxH` | The image cut in cells of W x H pixels, a row after another, each an image: `NAME_FRAMES` (an `Image` each, `&NAME_FRAMES[2]`) and `NAME_COUNT` |
| `--tiles` | Every machine but Spectrum and CPC: a background's tiles, its cells' (`--cell`, 8 x 8 by default) in their order, repeated ones kept, for a map of the program's: `NAME_TILES` (the bytes `*_set_tiles` takes), `NAME_TILE` their first (backgrounds' tiles counted apart from sprites'), `NAME_CELL` a cell's tiles, `NAME_COUNT` the cells; the NES's and the Game Boy's `NAME_ATTRIBUTES`, its palette; the SNES's bits by `--bpp`; the TMS9918's `NAME_COLORS` (mode 2: a byte a line; mode 1: each tile its group of 8's, warned where they differ); the C64's `NAME_COLORS` (a tile's color; in multicolor text 8-15) and `X_TILE_COLORS`, the background colors they share |
| `--set-name NAME` | What the images share is named so: `NAME_SPRITE_COLORS`, `NAME_PENS` (C64); default the one file's or folder's name, `IMAGES` with several |

| Option | What it does |
|--------|--------------|
| `--screen-mode N` | The screen mode: the CPC's (`CPC_MODE`, default 1); on the C64, 3 or 4 (`C64_SCREEN`) a graphic of its bitmap or multicolor bitmap instead of sprites; with `--tiles` the TMS9918's 1 or 2 (default) and the C64's 0 (default) or 1, multicolor text |
| `--piece 16` | Pieces of 16 x 16 on the MSX and the SNES, 8 x 16 on the Master System, the Game Gear, the NES and the Game Boy (default 8 x 8) |
| `--first N` | The first pattern (MSX) or sprite tile taken by all the images (default 0; on the SNES with pieces of 16 x 16, bits 0 and 4 clear; backgrounds' tiles counted apart from it) |
| `--preview` | The first image as the machine shows it, a PNG on the standard output; the warnings on the standard error ([Warnings](#warnings)) |
| `--palette-file FILE` | Each pixel the index of the nearest of the palette file's colors ([Colors](#colors)); not with `--palette` |
| `--palette` | The images' colors made the program's palette, `X_PALETTE` (X the name, or the folder's), for `set_palette` |
| `--background` | SNES: the image a background's tiles and map instead of a sprite (see below) |
| `--bpp N` | With `--background`: the tiles' bits, 2, 4 (default) or 8, as the background's mode has them |
| `--cell-palette N` | With `--background`: the cells' palette, 0-7 (default 0); `--palette` puts its colors there |

Each image has a doc comment with its picture, so the editor's tooltip on
its name shows the sprite.

## Backgrounds

On the SNES, `--background` cuts the image in cells of 8 x 8 pixels and
makes:

- `NAME_TILES`: the tiles' bytes, each tile once (a cell that is another's
  mirror, across, down or both, uses that tile);
- `NAME_MAP`: a word for each cell, a row after another: its tile
  (from `--first`), its palette and its mirrors' bits;
- `NAME_W` and `NAME_H`: the map's cells across and down.

```
import "snes/screen"
#include output "imgconv {machine} res/level.png --background"

fn main() {
    snes_copy_to_vram(0x1000, &LEVEL_TILES[0], sizeof(LEVEL_TILES))
    snes_set_bg_tile_base(2, 0x1000)
    snes_set_bg_map(2, 0x4000, SNES_MAP_64X32)
    snes_put_bg_map(2, 0, 0, LEVEL_W, LEVEL_H, &LEVEL_MAP[0])
}
```

## Colors

On a machine of palettes (CPC, MSX2, Master System, Game Gear, NES,
SNES, Game Boy Color) an image is of indexes: a PNG with a palette (as Aseprite draws
with the game's) keeps its own, color 3 of the PNG color 3 of the
machine's palette; a PNG without one, with `--palette-file FILE`, takes
for each pixel the index of the nearest of the file's colors (a GIMP or
JASC palette, the one the program sets: [Palette files](#palette-files)).
A tile's colors are of one of the machine's palettes (the Master
System's and the Game Gear's 16 colors, the NES's and the Game Boy
Color's 4: its attributes; the SNES's of the tile's bits); the CPC's pens and the MSX2's 16 are one.

Otherwise, without `--palette`, each pixel takes the machine's nearest
color:

- **Spectrum**: dark pixels are paper, the others ink.
- **CPC**: the pens as the program starts.
- **MSX**, **SG-1000**, **ColecoVision**: a layer for each of the TMS9918's colors.
- **Master System**, **Game Gear**: the TMS9918's colors (`sms_set_tms_palette`).
- **Game Boy**: its 4 grays as `gb_set_grays` gives them (a sprite's 3: its color 0 is transparent).
- **NES**, **SNES**: no colors of their own: the image's colors are indexes in the order they come, from 1, as with `--palette` (which writes them as a palette too).

With `--palette` (CPC, MSX2, Master System), a PNG with a palette gives
each pixel its index there; one without gives the colors in the order
they come (files by name, from the top left), from 1. A folder's PNGs
share one palette or have none. On the Spectrum and the MSX1 the palette
is empty.

A pixel with alpha under 128 is transparent. An image is made a whole
number of bytes or pieces; the rest is transparent.

## Palette files

A GIMP (`.gpl`) or JASC (`.pal`) palette, as Aseprite, GIMP, Krita and
Lospec export them, given like an image is made a `Palette` (named as its
file, `game.gpl`: `GAME`, or by `--name`, its only option): its colors
from the machine's color 0, each the nearest the machine has.

```
import "screen"
#include output "imgconv {machine} res/day.gpl res/night.gpl"

fn main() {
    set_palette(&NIGHT)
}
```

How many colors fit: CPC 16, MSX2 16, Master System, Game Gear and NES
32, Game Boy Color 64, SNES 255. On the Spectrum, the MSX1, the SG-1000, the ColecoVision
and the C64 the palette is empty (their colors are fixed). A palette for
other colors than from 0 (one of the SNES's 8): set its `first`
(`NIGHT.first = 48`) before `set_palette`.

The Z51 manual's [sprites](../z51c/07-library.md) has the functions that
show the images.

## Warnings

Where the machine cannot show an image as it was drawn, imgconv tells it
as a warning in its output (`#warning`), which z51c gives at the
`#include output` line:

- colors the machine has not, shown as its nearest
  (`ship.png: colors the machine has not, shown as its nearest: #FFFF00 as #CCC360`);
- two colors made one (the Spectrum's ink, a CPC pen, a palette's color);
- a C64 multicolor pixel of two colors (a pixel there is 2 wide);
- more TMS9918 sprites on a line than it shows (4; the MSX2's 8).

`--preview` writes the first image as the machine shows it, a PNG (the
Spectrum's white on black; the CPC's mode 0 and the C64's multicolor
bitmap twice as wide, mode 2 twice as tall), and the warnings on the
standard error: the picture of RIDE51's Properties.

## Limitations

- Input is PNG only.
- Images of two commands loaded at once must not share patterns or tiles
  (`--first`; one command's never do); past the machine's 256, it is an
  error.
- One screen mode for all the images of a command (the CPC's, the C64's
  bitmaps').
- Tiles (`--tiles`) not on Spectrum and CPC (no tiles); TMS9918's mode 1
  colors are a group of 8 tiles', C64's background colors (`X_TILE_COLORS`)
  the command's, not each image's.
- Backgrounds only on the SNES, one palette for all of an image's cells;
  a folder's images do not share their tiles.
