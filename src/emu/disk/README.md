# emu/disk — floppy disks, the µPD765A and the WD1793

Part of `emuchips` (the chips machines share, 15 §6; D-011). C99 (D-017). Prefix (D-030): `disk_` / `Disk` / `DISK_`.

Disks as their tracks' bytes, the image files that make them, and the
NEC µPD765A controller, as the Spectrum +3 and the Amstrad CPC 6128 have
it, and the WD1793, as the Beta 128 has it and the MSX's disk interfaces
(a WD2793, the same commands) will (D-060, D-080, D-083, D-098).
TR-DOS's formats (`zx_disk_image`) use them.

| File | Contents |
|------|----------|
| `disk.h/.c` | A floppy disk as each track's MFM bytes (6250, the clockless A1/C2 marked): tracks formatted from their sectors (deleted marks, CRC errors, IDs without data; gap 3 shortened to fit) and scanned back as a controller finds them; drives; weak bytes |
| `disk_image.h/.c` | Formats as data (name, extension, open, save), a machine's list searched by extension |
| `disk_fdi.c`, `disk_udi.c`, `disk_td0.c`, `disk_dsk.c` | FDI; UDI (the disk byte for byte, CRC-32 checked); TD0 (Teledisk, its LZHUF decompression; saved uncompressed); DSK, standard and extended (the +3's and the CPC's) |
| `disk_wd1793.h/.c` | The WD1793 and four drives (prefix `disk_wd_`), lazy: its state a function of time brought up to each access; every command (type I with step rates and verify, read/write sector, read address, read/write track, force interrupt), the disk's bytes met at 300 rpm (LOST DATA, RECORD NOT FOUND after 5 index pulses), the head unloading after 15, the master reset |
| `disk_upd765.h/.c` | The µPD765A and two drives, lazy: every command NEC's datasheet gives, the disk's bytes at 300 rpm, wired as the +3 and the CPC wire it (4 MHz, no DMA, no terminal count, only US0) |

Design notes:
- Lazy: a controller's state is a function of time, brought up to each
  access; nothing runs per T-state.
- The WD1793's READY is the head loaded, as the Beta 128 wires it, or an
  input the machine drives (`ready_wired`: the MSX's drives, a disk in and
  the motor on).
- A drive select may reach no drive (`wired`: the MSX's interfaces with
  one drive, or none selected): its head never at track 0, so Restore
  ends in a seek error after 255 steps (openMSX's dummy drive).

Limitations:
- Only MFM tracks of 6250 bytes at most (UDI's FM, weak bits and
  compressed tracks, TD0's FM tracks are refused; a track whose sectors
  cannot fit in a revolution is refused; with FM selected a controller
  finds nothing, and a track it writes is unreadable).
- FDI cannot tell size codes 6 and 7's CRC flags from its no-data and
  deleted bits (taken as good); TD0 has no ID CRC errors and sectors
  without an ID are left out.
- The µPD765A: no interrupts for a drive's READY changing, no DMA mode,
  no motor spin-up (ready at once).
