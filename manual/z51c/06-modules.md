# Modules and the preprocessor

Part of the [Z51 manual](README.md).

## import

```
import "zx/screen"            // the library's lib/zx/screen.z51
import "enemies"              // enemies.z51: the program's folder, -I folders, lib/common
import "levels/data"          // levels/data.z51
import asm "routines.asm"     // an assembly file in the program
```

- A module is a `.z51` file, read once however many files import it.
- **Everything is public**, but a name that starts with `_`, which is
  private to its file. A file sees the names of the modules it imports
  itself, not of those they import (a program of `import "sprites"`
  writing `ScreenX` imports `"screen"` too). Names are used without the
  module's name (`print`, not `text.print`); two modules with the same
  public name is an error.
- Types can be used before they are declared, in any file.
- Only what the program uses goes into it: importing a module costs
  nothing for the functions not called.

A module is looked for in the importing file's folder, then in each
`-I` folder (the project's include folders in RIDE51), then in the
library (`data/z51/lib`, its `common` part, then its root).

A machine's module is imported with its folder: `zx/`, `cpc/`, `msx/`,
`sms/`. Only the program's machine's can be imported (`import
"msx/screen"` in a Spectrum program is an error), and a name without a
folder is never looked for in a machine's folder. A program for several
machines imports each one's under `#if ZX`, `#elif CPC`, ...

## #define, #include and conditions

```
#define DEBUG                 // a name
#define LEVELS 8              // a name and a number

#if LEVELS > 4 && !defined(DEMO)
const BIG = true
#elif defined(DEBUG)
const BIG = false
#else
#error "no levels"
#endif

#ifdef DEBUG
#warning "a debug build"
#endif

#include "table.inc"          // the file's text, here, each time
#allow widen                  // the named diagnostics off on the next line
```

- `#define` gives a name or a number to the conditions: it is **not**
  text substitution. For values in the code, use `const`. Its value is
  numbers and other `#define`s; a `const`'s or a `var`'s name there is
  an error.
- `-D NAME[=N]` on the command line (or the project's defines in
  RIDE51) is a `#define`.
- `#ifdef`, `#ifndef`, `#if`, `#elif`, `#else`, `#endif`; `#if` takes
  numbers, `defined(NAME)`, comparisons, `&&`, `||` and `!`.
- A function whose body is all left out, or all under `if false` (or a
  `const` that is false), costs nothing: it has no code, and its calls
  are gone, in every mode, whatever its parameters; only their
  arguments' calls, if any, are made (a pointer to it still points to a
  RET). Debug calls (`trace(...)` under `#ifdef DEBUG`) need not be
  removed for a release. RIDE51 shows the lines left out in grey.
- `#error "..."` stops the build with the text; `#warning "..."` is a
  warning of your own.
- `#include` puts a file's text in place, every time (16 levels at
  most); `import` is the way to share code.
- `#include output "command"` puts there what a command writes, as Z51
  text: see [files through commands](03-types-and-data.md#files-through-commands).
- `#allow` is described in [the compiler](02-compiler.md#diagnostics-and-allow).
