# fileformat — ZX Spectrum, Amstrad CPC, MSX and Master System file formats, as bytes

A library of its own: the emulator (`emu/zx`, saving and loading a running
machine) and the Z51 assembler and compiler (writing a program) share the
formats, so each is written once. C99 (D-017). A folder for each machine
(`zx/`, `cpc/`, `msx/`, `sms/`), what they share at the top. Prefix (D-030): `fmt_` /
`Fmt` / `FMT_`, then the machine (`fmt_zx_tap_`, `fmt_cpc_cdt_`; `fmt_cpm_`
shared): distinct from the emulators' `zx_` and `cpc_`. Depends only on
`core`.

| File | Contents |
|------|----------|
| `fmt_cpm.h/.c` | A CP/M disk (+3DOS's and AMSDOS's file system) with files and their DOS's headers, as a standard DSK |
| `zx/fmt_zx_sna.h/.c` | SNA: the 27-byte header both ways, the 128K layout |
| `zx/fmt_zx_tap.h/.c` | TAP: writing blocks and headers (the Z51 compiler's .tap, the tests' tapes) |
| `zx/fmt_zx_trd.h/.c` | TRD (TR-DOS disks): the geometry from the information sector or the size, a disk as TR-DOS's FORMAT leaves it |
| `zx/fmt_zx_scl.h/.c` | SCL (TR-DOS's files): to a TRD (laid from track 1, the catalogue and information sector filled in) and back (the deleted left out) |
| `zx/fmt_zx_tap_disk.h/.c` | A tape's program as a disk that boots it (the IDE's `zx.output` trd and dsk): its files on a blank TR-DOS or +3DOS disk, the first program "boot" or "DISK", its loader's LOADs made the disk system's; a boot program made for a tape of CODE alone |
| `zx/fmt_zx_tzx.h/.c` | A tape as a TZX (the IDE's `zx.output` tzx): each TAP block a standard-speed block (10h) |
| `zx/fmt_zx_plus3dos.h/.c` | A +3DOS disk (the +3's format, as FORMAT makes it) with files and their +3DOS headers |
| `cpc/fmt_cpc_sna.h/.c` | The CPC's SNA: the header's layout (the emulator's snapshots read and write it) and a snapshot written from a state (Z51's) |
| `cpc/fmt_cpc_cdt.h/.c` | A CPC tape (CDT) with files as the firmware saves them (Z51's .cdt, the tests' tapes); its records and headers read back (ride-cpc starting a tape's program at once) |
| `cpc/fmt_cpc_amsdos.h/.c` | An AMSDOS data disk (the CPC's) with a binary program and its AMSDOS header (the IDE's `cpc.output` dsk) |
| `msx/fmt_msx_cas.h/.c` | MSX tapes as CAS files: the blocks' mark, a binary file (BLOAD's), an ASCII file (Z51's .cas, the tests' tapes; msxcore reads them with it) |
| `msx/fmt_msx_rom.h/.c` | A RAM program as a 16 KB MSX cartridge whose INIT copies it to the RAM (Z51's .rom) |
| `sms/fmt_sms_rom.h/.c` | Master System cartridges (Z51's .sms): the export BIOS's header and checksum (ride-sms's too), a program in the ROM, a RAM program with the code that copies it |

Design notes:
- Only the formats: no machine. A caller fills the registers and the memory;
  where PC goes (the 48K pushes it on the stack) is the caller's.

Limitations:
- The Z80 format still lives in `emu/zx` (`zx_snapshot`); reading TAP
  as pulses in `emu/tape` (`fmt_zx_tap_disk` reads a tape's files, as
  bytes, for itself).
- A tape as a disk: loaders that load in a loop or by GO TO out of the
  tape's order are not followed; headerless blocks, arrays and DATA are
  refused.
- The 128K SNA is written, not read (the emulator has no 128K model yet).
- An MSX cartridge of a RAM program holds 16336 bytes and runs from
  8000h or above; its INIT puts page 2 in page 3's primary slot (a RAM
  in an expanded slot is not looked for).
