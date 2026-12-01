# Third-party material

RIDE51's own code is under the MIT licence (`LICENSE`). This file lists
what RIDE51 contains or uses that belongs to others, and the terms under
which it does so.

## ZX Spectrum ROMs (Amstrad)

The source and the binary packages ship these ROM images in `data/zx/`, for zx51 to
emulate the machines they come from. They are not RIDE51's and are not
under the MIT licence: they keep their copyright, and their copyright
messages are unaltered.

| File | Machine | Copyright |
|------|---------|-----------|
| `48.rom` | ZX Spectrum 48K | © 1982 Sinclair Research Ltd (now owned by Amstrad) |
| `48es.rom` | ZX Spectrum 48K, Spanish | © 1982 Sinclair Research Ltd (now owned by Amstrad) |
| `128-0.rom`, `128-1.rom` | ZX Spectrum 128K | © 1986, 1982 Sinclair Research Ltd (now owned by Amstrad) |
| `128s.rom` | ZX Spectrum 128K, Spanish | © 1985, 1982 Sinclair Research Ltd (now owned by Amstrad) |
| `p2.rom` | ZX Spectrum +2 | © 1982, 1986 Amstrad |
| `p2s.rom` | ZX Spectrum +2, Spanish | © 1982, 1986 Amstrad |
| `p2f.rom` | ZX Spectrum +2, French | © 1982, 1986 Amstrad |
| `p2a40.rom` | ZX Spectrum +2A/+3, version 4.0 | © 1982, 1986, 1987 Amstrad |
| `p2a41.rom` | ZX Spectrum +2A/+3, version 4.1 | © 1982, 1986, 1987 Amstrad |
| `p2as.rom` | ZX Spectrum +2A/+3, Spanish | © 1982, 1986, 1987 Amstrad |

**Amstrad have kindly given their permission for the redistribution of
their copyrighted material but retain that copyright.**

The permission was given by Cliff Lawson of Amstrad plc on
comp.sys.sinclair and comp.sys.amstrad.8bit ("Amstrad ROM permissions",
31 August 1999). The parts that apply:

> "1) What exactly do you have to do to use Sinclair ROMs in an emulator,
> such as acknowledgements etc?"
>
> Amstrad are happy for emulator writers to include images of our
> copyrighted code as long as the (c)opyright messages are not altered and
> we appreciate it if the program/manual includes a note to the effect
> that "Amstrad have kindly given their permission for the redistribution
> of their copyrighted material but retain that copyright".
>
> "2) Can you charge a shareware fee for an emulator that uses the
> Sinclair ROMs?"
>
> No. No one should be charging for the ROM code because (as a result of
> the point above) there are loads of freely available images anyway. If I
> ever thought someone was charging for the ROM images then I'd make them
> available as a free download on the www.amstrad.com web site. Naturally I
> imagine that some emulator writers want to charge a shareware fee for
> the code they have written and we have absolutely no problem with that
> as long as they aren't, in any sense, charging for the parts of the code
> that are (c)Amstrad and (c) Sinclair.
>
> "3) Can you modify the ROMs, for instance to enable tape loading and
> saving, and if so what are the requirements?"
>
> The ROM code is simply a tool to let the emulator writers make a program
> that works as close to the original machine as possible. If they choose
> to modify the behaviour in any way then that's entirely up to them [...]
>
> "4) Can you distribute modified ROMs?"
>
> If you like (with that (c) proviso).
>
> "5) Does this apply to all ROMs, Interface 1+2, ZX80, ZX81, Spectrum 48,
> 128, +2, +2A and +3."
>
> I think Amstrad only bought the rights to Spectrum 48/128 from Sinclair
> and then produced the + machines ourselves. I do not believe the (c) for
> ZXs or IF1/2 has anything to do with Amstrad.
>
> Cliff Lawson, Amstrad plc

z51 also gives a Spectrum program the state the 48K's ROM leaves where
`RANDOMIZE USR` enters it (`src/z51/z51_asm_zx.c`): the system
variables, BASIC's stack and the user graphics A to U, which are the
ROM's own letters. That is ROM material too, under the same permission.

So: the ROMs may be redistributed for use with emulators; nobody may be
charged for them; whoever redistributes RIDE51's package must keep them
with their copyright messages and this notice.

Not shipped, because no permission to distribute them is known: the
Pentagon 128's ROM, TR-DOS (Technology Research) and the Inves
Spectrum+'s ROM (Investrónica). Whoever wants those machines puts their
ROMs in `data/zx/` (or gives zx51 `--rom-dir`), under their owners' terms.

## Amstrad CPC ROMs (Amstrad, Locomotive Software)

The source and the binary packages ship these ROM images in `data/cpc/`,
for cpc51 to emulate the machines they come from. They are not RIDE51's
and are not under the MIT licence: they keep their copyright, and their
copyright messages are unaltered.

| File | Contents | Copyright |
|------|----------|-----------|
| `cpc464.rom` | Amstrad CPC 464: the firmware (OS 1.0) and BASIC 1.0 | © 1984 Amstrad Consumer Electronics plc and Locomotive Software Ltd |
| `cpc6128.rom` | Amstrad CPC 6128: the firmware (OS 3.0) and BASIC 1.1 | © 1985 Amstrad Consumer Electronics plc and Locomotive Software Ltd |
| `amsdos.rom` | AMSDOS 0.5, the 6128's disk system | Amstrad Consumer Electronics plc and Locomotive Software Ltd |

**Amstrad have kindly given their permission for the redistribution of
their copyrighted material but retain that copyright.**

The permission is the one quoted above for the Spectrum's ROMs (Cliff
Lawson of Amstrad plc, "Amstrad ROM permissions", 31 August 1999), which
he cross-posted to comp.sys.amstrad.8bit:

> I've cross-posted this to c.s.a.8 because it applies equally well to
> all the CPC stuff (though some bits of that are also (c)Locomotive so
> you need to seek their permission too - however I don't think there's
> ever a problem in so doing [...]

Locomotive Software wrote BASIC, and parts of the firmware and AMSDOS,
for Amstrad. No permission of Locomotive Software's to redistribute them
is known to RIDE51; the ROMs are shipped, as the CPC's emulators have
long shipped them, in the belief Amstrad expressed above. Should
Locomotive Software's successors object, they will be removed.

So, as for the Spectrum's: the ROMs may be redistributed for use with
emulators; nobody may be charged for them; whoever redistributes
RIDE51's package must keep them with their copyright messages and this
notice.

## Tools the IDE downloads

RIDE51 does not include any compiler, assembler or library. Its tools
manager (Tools ▸ Platforms and tools...) downloads them when the user asks,
from their authors or from RIDE51's own builds of their official sources
(`ride51-tools`), and installs them in `tools/` beside the IDE. Each keeps
its own licence, which the dialog shows before installing: Open Watcom,
DJGPP, Allegro, JGMOD, MikMod, NASM, SjASMPlus and z88dk among them.
