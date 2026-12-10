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
  res/            the resources (graphics, data): copied beside the program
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

## The Project panel

On the left: the project's sources and resources as folders. From its
context menu, files and folders are created, renamed and deleted (open
documents follow the change). For the assemblers that build from one file
(NASM alone, SjASMPlus), **Set as main** marks the one the program is
made from.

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
or in the emulator's own window) and the emulated machine (on MS-DOS the
CPU, clock, memory, video and sound card; on the Spectrum the model and
ROMs; on the CPC the model and the CRTC type; on the MSX and the Master
System the model). On the Spectrum and the CPC,
**Fast tape loading** (on by default) loads a tape's program at once; off,
it loads at the tape's speed, as on the machine. There can be several, and one is active:
chosen in the toolbar's list beside Run or in **Project ▸ Run configuration**.

## Project settings

**Project ▸ Project settings...** edits all of it, in tabs:

- **General**: name, toolchain, main file, the source, resource and dist
  folders.
- **Build**: per configuration and per target, or for all: optimization, debug
  information, defines, include and library folders, warnings, memory
  model or protected mode (MS-DOS), output format (Spectrum: `.sna`,
  `.tap`, a TR-DOS or a +3DOS disk; CPC: `.cdt`, `.sna` or `.dsk`; MSX: a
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
