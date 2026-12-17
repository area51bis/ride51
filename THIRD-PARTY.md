# Third-party material

RIDE51's own code is under the MIT licence (`LICENSE`). This file lists
what RIDE51 contains or uses that belongs to others, and the terms under
which it does so.

## ZX Spectrum ROMs (Amstrad)

The source and the binary packages ship these ROM images in `data/zx/`, for ride-zx to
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
ROMs in `data/zx/` (or gives ride-zx `--rom-dir`), under their owners' terms.

## Amstrad CPC ROMs (Amstrad, Locomotive Software)

The source and the binary packages ship these ROM images in `data/cpc/`,
for ride-cpc to emulate the machines they come from. They are not RIDE51's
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

## C-BIOS (the MSX's BIOS)

The source and the binary packages ship C-BIOS 0.29a's MSX1 and MSX2
ROMs in `data/msx/`, for ride-msx to boot cartridges without a real
machine's BIOS (16 §8, D-098, D-100), and its MSX-MUSIC ROM (D-105). From https://cbios.sourceforge.net/ (cbios-0.29a.zip),
unaltered.

| File | What |
|------|------|
| `cbios_main_msx1.rom` | The BIOS, international, 60 Hz |
| `cbios_main_msx1_eu.rom` | The BIOS, international, 50 Hz |
| `cbios_main_msx1_br.rom` | The BIOS, Brazilian |
| `cbios_main_msx1_jp.rom` | The BIOS, Japanese |
| `cbios_logo_msx1.rom` | The boot logo |
| `cbios_main_msx2.rom` | The MSX2 BIOS, international, 60 Hz |
| `cbios_main_msx2_eu.rom` | The MSX2 BIOS, international, 50 Hz |
| `cbios_main_msx2_br.rom` | The MSX2 BIOS, Brazilian |
| `cbios_main_msx2_jp.rom` | The MSX2 BIOS, Japanese |
| `cbios_sub.rom` | The MSX2 sub-ROM |
| `cbios_logo_msx2.rom` | The MSX2 boot logo |
| `cbios_music.rom` | MSX-MUSIC's ROM (ride-msx's MSX-MUSIC cartridge) |

Its licence (2-clause BSD), from C-BIOS's `doc/cbios.txt`:

> Copyright (c) 2002-2005 BouKiCHi.  All rights reserved.
> Copyright (c) 2003 Reikan.  All rights reserved.
> Copyright (c) 2004-2006,2008-2010 Maarten ter Huurne.  All rights reserved.
> Copyright (c) 2004-2006,2008-2011 Albert Beevendorp.  All rights reserved.
> Copyright (c) 2004-2005 Patrick van Arkel.  All rights reserved.
> Copyright (c) 2004,2010-2011 Manuel Bilderbeek.  All rights reserved.
> Copyright (c) 2004-2006 Joost Yervante Damad.  All rights reserved.
> Copyright (c) 2004-2006 Jussi Pitkänen.  All rights reserved.
> Copyright (c) 2004-2007 Eric Boon.  All rights reserved.
>
> Redistribution and use in source and binary forms, with or without
> modification, are permitted provided that the following conditions
> are met:
> 1. Redistributions of source code must retain the above copyright
>    notice, this list of conditions and the following disclaimer.
> 2. Redistributions in binary form must reproduce the above copyright
>    notice, this list of conditions and the following disclaimer in the
>    documentation and/or other materials provided with the distribution.
>
> THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
> IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
> OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
> IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
> INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
> NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
> DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
> THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
> (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
> THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

## AltirraOS and Altirra BASIC (the Atari 8-bit computers' firmware)

The source and the binary packages ship Avery Lee's replacements for
Atari's OS and BASIC in `data/atari/`, for ride-atari to start without a
real machine's ROMs (22 §7, D-148). Taken from atari800's `src/roms`
(https://github.com/atari800/atari800), where they are arrays in C,
written out as the bytes they hold, unaltered.

| File | What |
|------|------|
| `altirraos_xl.rom` | AltirraOS 3.11 for the XL/XE and the XEGS, 16 KB |
| `altirraos_800.rom` | AltirraOS 3.11 for the 400/800, 10 KB |
| `altirra_basic.rom` | Altirra BASIC 1.59 (its notice says 1.58), 8 KB |

Their notice, from those files:

> Altirra - Atari 800/800XL emulator
> Kernel ROM replacement, version 3.11
> Copyright (C) 2008-2018 Avery Lee
>
> Altirra BASIC, version 1.58
> Copyright (C) 2008-2022 Avery Lee
>
> Copying and distribution of this file, with or without modification,
> are permitted in any medium without royalty provided the copyright
> notice and this notice are preserved.  This file is offered as-is,
> without any warranty.

## TriCNES (the NES PPU's exact path)

`src/emu/nes/nes_ppu_exact.c`, the PPU by the half dot (18 §3, §4), is
ported from TriCNES's PPU (https://github.com/100thCoin/TriCNES, the
emulator of AccuracyCoin's author), rewritten in C. Its license:

> MIT License
>
> Copyright (c) 2025 Chris Siebert
>
> Permission is hereby granted, free of charge, to any person obtaining a copy
> of this software and associated documentation files (the "Software"), to deal
> in the Software without restriction, including without limitation the rights
> to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
> copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all
> copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
> OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.

## Tools the IDE downloads

RIDE51 does not include any compiler, assembler or library. Its tools
manager (Tools ▸ Platforms and tools...) downloads them when the user asks,
from their authors or from RIDE51's own builds of their official sources
(`ride51-tools`), and installs them in `tools/` beside the IDE. Each keeps
its own licence, which the dialog shows before installing: Open Watcom,
DJGPP, Allegro, JGMOD, MikMod, NASM, SjASMPlus, z88dk, asm6f, cc65,
MADS, PVSnesLib, GCC for the 68000, SGDK, RGBDS and GBDK-2020.
