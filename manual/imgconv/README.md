# imgconv manual

This manual describes imgconv 0.1.0, RIDE51's image converter: it makes
PNG images a machine's sprites, tiles and palette, as Z51 source. It is in
RIDE51's `tools/` folder, where a Z51 program's commands find it.

## Using it

A Z51 program runs it through `#include`, and the compiler keeps its
output until the image or imgconv changes:

```
import "sprites"
#include "res/sprites" | "imgconv {machine} {file}"
#include "res/logo.png" | "imgconv {machine} LOGO"
```

On its own:

```
imgconv MACHINE NAME [options] < FILE.png
imgconv MACHINE FOLDER [options]
```

`imgconv --version` prints its version.

| Argument | What it is |
|----------|------------|
| `MACHINE` | `zx48`, `zx128`, `cpc464`, `cpc6128`, `msx1`, `msx2` or `sms` (`{machine}` in a command) |
| `NAME` | One PNG, read from the standard input: an `Image` named `NAME` and its bytes `NAME_DATA` (on the MSX, also `NAME_COLORS`) |
| `FOLDER` | Its `.png` files, by name, each an image named as its file (`ship_1.png` is `SHIP_1`), their patterns or tiles one after another |

| Option | What it does |
|--------|--------------|
| `--mode N` | The CPC's mode (default 1) |
| `--piece 16` | Pieces of 16 x 16 on the MSX, 8 x 16 on the Master System (default 8 x 8) |
| `--first N` | The first pattern (MSX) or sprite tile (Master System) taken (default 0) |
| `--palette` | The images' colors made the program's palette, `X_PALETTE` (X the name, or the folder's), for `set_palette` |

## Colors

Without `--palette` each pixel takes the machine's nearest color:

- **Spectrum**: dark pixels are paper, the others ink.
- **CPC**: the pens as the program starts.
- **MSX**: a layer for each of the TMS9918's colors.
- **Master System**: the sprites' palette as the program starts.

With `--palette` (CPC, MSX2, Master System), a PNG with a palette gives
each pixel its index there; one without gives the colors in the order
they come (files by name, from the top left), from 1. A folder's PNGs
share one palette or have none. On the Spectrum and the MSX1 the palette
is empty.

A pixel with alpha under 128 is transparent. An image is made a whole
number of bytes or pieces; the rest is transparent.

The Z51 manual's [sprites](../z51c/07-library.md) has the functions that
show the images.

## Limitations

- Input is PNG only.
- Two images or folders loaded at once must not share patterns or tiles
  (`--first`); past the machine's 256, it is an error.
