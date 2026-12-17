# Your own compilers and libraries

Part of the [RIDE51 manual](README.md).

Every compiler, assembler and library RIDE51 knows is a file of its
**catalog**: what the tool is and where to download it, the command
lines its steps are given for each setting, how its errors are read,
and, for a library, what each toolchain needs to use it. Nothing about
them is inside RIDE51's program, so another one is just another file.

| Folder | What it has |
|--------|-------------|
| `data/catalog/` | RIDE51's own: read only, replaced by each new version |
| `config/ride51/catalog/` | Yours, with the same folders |

Each has `tools/`, `toolchains/`, `libraries/` and `templates/` (the
first source of a new project). A file of yours with the `id` of one of
RIDE51's takes its place (a toolchain: all its platforms); otherwise each
`id` is one file's (a tool's and a library's alike). RIDE51 reads
the catalog when it starts. A file with a mistake is left out, and the
Output panel says which and why (file, line) at each build, as does
**Tools ▸ Platforms and tools** (its **Catalog** line and **Catalog
problems...**); RIDE51's files are examples of everything below.

The files are JSON, with `//` comments allowed, and start with
`"format": 1`. `"order"` sorts the lists (Platforms and tools, the
toolchains of a platform: the first is a new project's default).

## A tool

`tools/mycc.json`:

```json
{
    "format": 1,
    "id": "mycc",
    "name": "My C",
    "platforms": ["msdos"],
    "version": "1.0",
    "description": "A C compiler for DOS",
    "program": "mycc",
    "hosts": {
        "linux-x64": { "bin": "bin", "download": "linux" }
    },
    "downloads": {
        "linux": { "url": "https://example.org/mycc-1.0.tar.xz",
                   "sha256": "<its SHA-256: 64 hexadecimal digits>",
                   "size": 123456, "archive": "tar.xz" }
    },
    "environment": ["PATH=${bin}${pathsep}${env:PATH}"],
    "diagnostics": [
        { "pattern": "^(.+):(\\d+): (\\w+): (.*)$",
          "file": 1, "line": 2, "severity": 3, "message": 4 }
    ],
    "settings": [
        { "key": "tool.mycc.flags", "type": "string", "default": "",
          "page": "toolOptions", "label": "My C",
          "description": "Options given to mycc besides the settings' own" }
    ]
}
```

- `program`: the file in `bin` that shows it is installed (without
  `.exe`). RIDE51 finds the tool where you **Locate...** it, in its own
  `tools/<id>/`, through `rootVariable` (a variable its installer sets)
  or in `PATH`.
- `hosts`: per computer (`linux-x64`, `linux-arm64`, `windows-x64`, or
  `*` for any) the folder of its programs and the download it comes
  from; without downloads it is only located. A download: `url`
  (https), `sha256`, `size`, `archive` (`tar.xz` or `zip`), `root` (the
  archive's folder that is the tool's) and `keep` (what of it is kept).
- `diagnostics`: how its messages are read, the first rule that matches
  each line deciding: a regular expression and which of its groups are
  the `file`, `line`, `column`, `severity` (error, warning, note, info),
  `code` and `message`. `"mark": "error"` only marks a line (a summary).
- `includeDirectives`: for an assembler that does not write the files a
  source includes, its directives, so a change to them rebuilds it:
  `{"words": [{"word": "include", "nested": true}, {"word": "incbin"}],
  "labels": "none"}` (`first-column`: a word in the first column is a
  label; `marked`: `name:` or `.name`).
- `includesFrom`: where the editor finds the headers its compiler
  searches by itself, read from the tool as each build runs it:
  `"z88dk-config"` (zcc's configuration of the target, library and
  subtype), `"gcc"` (gcc's own search list) or `"env:INCLUDE"` (a
  variable of its environment, Open Watcom's).
- `settings`: its own options, shown in Project settings (`page`:
  `tools`, `build`, `platform`, `toolOptions`, `run`; `type`: `string`,
  `strings`, `paths`, `choice` with `values` `[["a", "A"], ...]`, `bool`,
  `int` with `minimum` and `maximum`).

## A toolchain

`toolchains/mycc.json`: how its tools build a program, one profile per
platform.

```json
{
    "format": 1,
    "id": "mycc",
    "name": "My C",
    "options": {
        "common": [
            ["build.defines", null, "-D${item}"],
            ["build.includeDirs", null, "-I${item}"],
            ["build.optimize", "none", "-O0"], ["build.optimize", "size", "-Os"],
            ["build.optimize", "speed", "-O2"]
        ]
    },
    "profiles": [{
        "platform": "msdos",
        "object": "${objectDir}/${stem}.o",
        "output": "${build}/${name}.exe",
        "newProject": { "main": "src/main.c", "template": "mycc.c" },
        "steps": [
            { "kind": "compile", "sources": "*.c", "tool": "mycc",
              "command": "${bin}/mycc${exe} -c -MD ${depfile} -o ${object}",
              "options": ["common", "$libraries.compile",
                          ["tool.mycc.flags", null, "${item}"]],
              "inputs": "${source}", "dependencies": "make", "verb": "Compiling" },
            { "kind": "link", "tool": "mycc",
              "command": "${bin}/mycc${exe} -o ${output}",
              "inputs": "${object}",
              "after": [["build.libraries", null, "-l${item}"], "$libraries.link"],
              "verb": "Linking" }
        ]
    }]
}
```

- A step: `compile` (each source matching `sources` into an object),
  `link` (the objects into the program) or `program` (the program from
  the project's main file). Its `command`, then its `options`, then its
  `inputs` (a link's, once per object), then its `after`.
- A row of options: `[setting, value, arguments]`, the arguments added
  when the setting has that value (`null`: any value; a list's items and
  a string's words each as `${item}`), and a fourth member, `when`, for
  rows that count only sometimes: `"dos.mode=protected"`,
  `"cpu=!8086"`, `"trait:stack-calls"` (a library linked has that trait).
  A name instead is a set of `options`. A choice the steps name must
  have a row for the value chosen, or the build says the toolchain cannot
  build with it.
- `$libraries.compile` and `$libraries.link`: where the libraries the
  project links put their arguments.
- `dependencies`: `make` (the tool writes `${depfile}` as make does),
  `scan` (RIDE51 reads the tool's `includeDirectives`) or `none`.
- In the templates: `${bin}`, `${root}`, `${exe}` (the tool's), `${source}`,
  `${sourceDir}`, `${sourceName}`, `${stem}`, `${object}`, `${objectDir}`,
  `${depfile}`, `${build}`, `${objects}`, `${name}`, `${output}`,
  `${symbols}`, and any setting (`${dos.format}`).
- More of a profile: `includes` (fixed headers for the editor, when its
  tool has no `includesFrom`),
  `environment`, `symbols` and `symbolFormat`, `lines` and `lineFormat`
  (what the debugger reads: RIDE51 reads `watcom-map`, `watcom-dwarf`,
  `djgpp-dwarf`, `coff-symbols`, `nasm-map`, `nasm-listing`,
  `sjasmplus-sld`, `z51-debug`, `z88dk-map`, `z80asm-listing`; other
  programs are debugged by their instructions), `requirements`
  (`{"if": "dos.format=com", "needs": "dos.memoryModel=small", "why":
  "..."}`), `conversions` (a program RIDE51 makes of the toolchain's:
  `amsdos-disk`, `tap-to-trd`, `tap-to-dsk`, `tap-to-tzx`) and `newProject`.

## A library

`libraries/mylib.json`: what is installed (as a tool: `platforms`,
`program`, `hosts`, `downloads`) and, for each toolchain it is built
for, its arguments:

```json
{
    "format": 1,
    "id": "mylib",
    "name": "My library",
    "platforms": ["msdos"],
    "program": "libmylib.a",
    "hosts": { "*": { "bin": "lib" } },
    "includes": ["${root}/include"],
    "needs": ["allegro"],
    "builds": {
        "djgpp": {
            "compile": "-I${root}/include",
            "link": "-L${root}/lib -lmylib",
            "debug": { "link": "-L${root}/lib -lmylibd" }
        }
    }
}
```

A project links it with `mylib` in **Libraries** (Project settings ▸
Build); `mylib:debug` takes its `debug` build. The libraries it `needs`
come with it. A build may `require` settings (`{"when":
"dos.mode=protected", "why": "..."}`) and have `traits` the toolchain's
rows test. `sources` is how its debugging information names its sources'
folder, so the debugger finds them where it is installed.
