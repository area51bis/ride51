# Projects

Part of the [RIDE51 manual](README.md).

## What a project is

A folder with a `ride51.json`: the program's name, its targets (the
machines it is built for), its toolchain and the settings it changes. A
project builds one program, for each of its targets.

```
mygame/
  ride51.json     the project: kept in version control
  src/            the sources: every file in it is built
  res/            the resources (graphics, data): converted into a Z51
                  program, copied beside an MS-DOS one
  res-zx48/       a target's own resources, in the place of res/'s
  build/          what the build writes, a folder per target and build
                  configuration (build/zx48/debug/)
  dist/           the program and its resources, ready to run or to give
                  away, a folder per target (dist/zx48/)
  .ride51/        your state of the project (open configurations,
                  breakpoints, watches): leave it out of version control
```

The source and resource folders can be others, or several, and outside
the project; `build/` and `dist/` are always inside it.

**File ▸ New project...** creates one: name, folder, platform and
toolchain, and, if wanted, a first source that already builds. **File ▸
Open project...** (Ctrl+Shift+O) opens a `ride51.json` or a project's
folder: in its file chooser a folder that holds a project is marked (a
folder with a box) and opens with Enter or a double
click. **File ▸ Recent projects** has the last ones opened. The project
button at the toolbar's left (the open project's name) has the same: New
project, Open project, the recent ones and Close project. Opening,
creating or closing a project closes the files open first (asking about
their changes). **File ▸ Open file...** (Ctrl+O) opens a file alone: it
is edited, but only a project builds and runs.

## Trusted projects

A project runs code of its own: building it runs its tools with its
options, and its Z51 files' external commands (`embed output "cmd"`,
`#include output "cmd"`) run as they are opened. So a project from a
folder you have not trusted asks first, **Trust and open project?**:

- **Trust project**: it opens, and its folder (and what is inside) is
  trusted from now on.
- **Preview in safe mode**: it opens to be read and edited, but nothing of
  it runs: the Z51 commands do not run (their output is a problem unless
  it is in the cache already), and Build, Run and Debug ask first whether
  to trust it. The Project panel shows "[safe mode]";
  **Project ▸ Trust project** trusts it.
- **Don't open**.

A project made with New project and RIDE51's own examples are trusted.
The list is `config/ride51/trusted.json`; to stop trusting a folder, take
it out of that file.

## The Project panel

On the left: the project's sources and resources as folders. From its
context menu, files and folders are created, renamed and deleted (open
documents follow the change). For the assemblers that build from one file
(NASM alone, SjASMPlus), **Set as main** marks the one the program is
made from.

## Resources

Each file of the resource folders is a resource with a name in the
program, its kind's prefix and its path in the folder: `ship.png` is
`IMG_SHIP` (an image), `enemy1/icon.png` `IMG_ENEMY1_ICON`, `level 1.bin`
`BIN_LEVEL_1` (its bytes). The panel shows it
beside the file. When a Z51 program builds, the resources are converted
and the program takes them with `import "res"`:

```
import "res"
import "sprites"

fn main() {
    load_image(&IMG_SHIP)
}
```

On MS-DOS they are copied into `dist/` beside the program.

A platform's own file goes in `res-<platform>/` (`res-snes/ship.png`,
`res-zx`, `res-cpc`) and is used instead of `res/`'s for its targets; a
target's in `res-<target>/` (`res-pal/ship.png`), instead of both. Each
is a resource of its own. **Add resource...** copies a file into the
folder of All targets (`res/`), a platform or a target, in the folder
chosen.

**Properties...** (Alt+Enter) gives a resource its name, what the build
does with it (convert, copy or nothing) and how an image is converted
(its type, its pieces, its palette...), for every target, a platform or
a target. On a folder they are for all the resources in it, on Resources
for all of them; a resource's own win. Its picture shows as the target
chosen shows it (its colors, its pixels' width), and under it what the
machine cannot show as drawn: colors it has not, two colors made one, a
C64 multicolor pixel of two colors, more sprites a line than it shows.
The build tells the same as warnings. With *Cell size* an image is a
sprite sheet: `res/hero.png` cut in cells of 16x16 is `IMG_HERO_FRAMES`
(`&IMG_HERO_FRAMES[2]`), `IMG_HERO_COUNT` of them. With *Type* Tiles
(every machine but Spectrum and CPC; the TMS9918's and the C64's for the
project's Screen mode) its cells are a background's tiles for your maps: `IMG_LEVEL_TILES`, the first `IMG_LEVEL_TILE`, each cell's
`IMG_LEVEL_CELL` tiles:

```
sms_set_tiles(IMG_LEVEL_TILE, &IMG_LEVEL_TILES[0], IMG_LEVEL_COUNT * IMG_LEVEL_CELL)
```

A palette file (`res/night.gpl`, GIMP's or JASC's `.pal`, as Aseprite
and GIMP export them) is `PAL_NIGHT`, its colors the machine's nearest:
`set_palette(&PAL_NIGHT)`. An image drawn in a palette's colors: a PNG
with that palette keeps its indexes; one without, its *Palette file*
property (`res/night.gpl`) gives each pixel the nearest of its colors.

*Command line* converts a resource with a tool of your own instead:
`maptool {file} --name {name}` becomes `#include output "maptool
'../../../res/level.tmx' --name BIN_LEVEL"` in the program's resources.

## Build configurations

Named sets of settings, `debug` and `release` to start with; more can be
added. The active one, chosen above the Project panel or in the Project
menu, is the one Build uses. A configuration only keeps what it changes
from the project: its optimization, or the program's file (a `tape` and a
`disk` configuration make both of the same program).

## Targets

The machines the program is built for: each a name and a platform, with
the settings it changes. A new project has one, named after its
platform; more are added in Project settings ▸ Build ▸ Target ▸ New...:
a Spectrum 48K and a 128K, or a Spectrum and a CPC from the same Z51
source (`#if ZX`, `#if CPC` for what differs; see the example
`examples/z51/lines`). The active one, chosen above the Project
panel or in **Project ▸ Target**, is the one Build, Run and Debug use;
**Build ▸ Build all targets** builds every one in the active build
configuration.

A setting of another platform in the project's or a configuration's
settings (the CPC's mode in a project that also builds for the Spectrum)
applies only to that platform's targets.

## Run configurations

How the program runs: its command line, the screen (in the Screen panel
or in the emulator's own window) and the emulated machine: the settings
its emulator has (on MS-DOS the CPU, clock, memory, video and sound card;
on the Spectrum the ROMs, the timings, the joystick, the AY's stereo; on
the CPC the CRTC type and the monitor; on the MSX the joystick, the
mapper and MSX-MUSIC; on the Master System the BIOS, the Light Phaser and
the mapper), as each emulator describes them. On the Spectrum, the CPC
and the MSX, **Fast load** (on by default) loads a tape's program at
once; off, it loads at the tape's speed, as on the machine. There can be several, and one is active:
chosen in the toolbar's list beside Run or in **Project ▸ Run configuration**.

## Project settings

**Project ▸ Project settings...** edits all of it, in tabs:

- **General**: name, toolchain, main file, the source, resource and dist
  folders.
- **Build**: per configuration and per target, or for all: optimization, debug
  information, defines, include and library folders, warnings, memory
  model or protected mode (MS-DOS), output format (Spectrum: `.sna`,
  `.tap`, `.tzx`, a TR-DOS or a +3DOS disk; CPC: `.cdt`, `.sna` or `.dsk`; MSX: a
  cartridge or a tape; Master System: a cartridge) and
  start address, the libraries it links, and extra options per tool.
  **Libraries** takes a library of the catalog by its name (`allegro`;
  `allegro:debug`, its debugging build), with its headers and the
  libraries it needs (JGMOD brings Allegro), or any other library by the
  name its linker takes.
- **Run**: the run configurations.
- **Code Style**: the project's indentation and line rules (see
  [Settings](05-settings.md)).

Each setting shows where its value comes from (default, platform,
project, a configuration, a target, `zx48 | debug`) and can be reset.

## Files without a project

A source opened without a project can be edited, but not built, run or
debugged: Build, Run and Debug need a project. Its completion and
navigation take it as a file of the platform its type belongs to (a
`.z51` the Spectrum's, the rest MS-DOS). **Tools ▸ Platform settings...**
edits each platform's settings, which its projects inherit.
