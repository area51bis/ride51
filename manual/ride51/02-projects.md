# Projects

Part of the [RIDE51 manual](README.md).

## What a project is

A folder with a `ride51.json`: the program's name, its platform, its
toolchain and the settings it changes. A project builds one program.

```
mygame/
  ride51.json     the project: kept in version control
  src/            the sources: every file in it is built
  res/            the resources (graphics, data): copied beside the program
  build/          what the build writes, one folder per build configuration
  dist/           the program and its resources, ready to run or to give away
  .ride51/        your state of the project (open configurations,
                  breakpoints, watches): leave it out of version control
```

The source and resource folders can be others, or several, and outside
the project; `build/` and `dist/` are always inside it.

**Project ▸ New project...** creates one: name, folder, platform and
toolchain, and, if wanted, a first source that already builds. **Project
▸ Open project...** opens a `ride51.json` or a project's folder: in its
file chooser a folder that holds a project is marked (◘, a folder with a
box in the modern style) and opens with Enter or a double click. Opening,
creating or closing a project closes the files open first (asking about
their changes).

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

## Run configurations

How the program runs: its command line, the screen (in the Screen panel
or in the emulator's own window) and the emulated machine (on MS-DOS the
CPU, clock, memory, video and sound card; on the Spectrum the model and
ROMs; on the CPC the model and the CRTC type). There can be several, and one is active.

## Project settings

**Project ▸ Project settings...** edits all of it, in tabs:

- **General**: name, platform, toolchain, main file, the source, resource
  and dist folders.
- **Build**: per configuration, or for all: optimization, debug
  information, defines, include and library folders, warnings, memory
  model or protected mode (MS-DOS), output format (Spectrum: `.sna`,
  `.tap`, a TR-DOS or a +3DOS disk; CPC: `.cdt`, `.sna` or `.dsk`) and
  start address, the platform's libraries, and extra options per tool.
- **Run**: the run configurations.
- **Code Style**: the project's indentation and line rules (see
  [Settings](05-settings.md)).

Each setting shows where its value comes from (default, platform,
project, configuration) and can be reset.

## Files without a project

A source can be built and run alone, without a project: it is built for
the platform its type belongs to (a `.z51` for the Spectrum, the rest for
MS-DOS), with the platform's settings, which **Tools ▸ Platform
settings...** edits. Those are also what new projects of that platform
start from.
