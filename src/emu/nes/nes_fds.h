/*
 * emu/nes/nes_fds.h - The Famicom Disk System (18 §5, D-111): its RAM
 * adapter as a cartridge, its drive and its disks.
 *
 * The RAM adapter goes in the Famicom's cartridge slot: 32 KB of RAM at
 * 6000h-DFFFh, the BIOS (8 KB, the user's: nes_fds_bios lists the good
 * dumps) at E000h-FFFFh, 8 KB of CHR RAM, the mirroring its 4025h's bit 3.
 * Its registers (NESdev's "Family Computer Disk System"; Mesen's order of
 * things within a cycle):
 * - 4020h-4022h: the timer, a 16-bit count down by the CPU cycle, its IRQ
 *   at 0, reloaded then and stopped unless it repeats; 4022h with bit 1
 *   loads it, without stops it and takes its IRQ away;
 * - 4023h: the disk's registers (bit 0) and the sound's (bit 1) on;
 * - 4024h the byte to write, 4025h the drive (motor, transfer reset, read
 *   or write, mirroring, CRC, ready, the byte's IRQ), 4026h the expansion
 *   port's outputs;
 * - 4030h the status (the timer's IRQ, a byte transferred, the head at the
 *   end; read, it takes both IRQs away), 4031h the byte read, 4032h the
 *   drive (no disk, not ready, protected), 4033h the port's inputs and the
 *   battery (good).
 *
 * The drive, as Mesen's: with the motor on and a disk in, the head goes to
 * the side's start (unless a transfer reset holds it there), 50 000
 * cycles, then a byte every 151, to the end, where the motor stops. A
 * read gives the bytes once the gap before a block ends (its first byte
 * not 0, the 80h mark, given without an IRQ), each with an IRQ if asked; a
 * write puts 4024h's, or the CRC while 4025h's bit 4 is set. All lazy: the
 * drive and the timer run at the adapter's accesses, their IRQ foreseen.
 *
 * A disk (`.fds`): sides of 65 500 bytes, its blocks without their gaps or
 * CRCs (fwNES's 16-byte header first, or none). In the drive a side is as
 * the disk has it: a gap, each block after its mark with its CRC and a
 * gap; writes go there, and nes_fds_image gives the blocks back as a file.
 * A side is changed as a person does: the disk out, the other in a while
 * later (the BIOS waits to see it out).
 *
 * The sound (4040h-4092h, with 4023h's bit 1), as Mesen's: a wave of 64
 * 6-bit steps (written while 4089h's bit 7 holds it), its 12-bit
 * frequency moved by the modulator (a 7-bit counter stepped by a table of
 * 64, its output by NESdev's formula), the volume's and the modulator's
 * envelopes (408Ah their speed), the master volume; a chip of the APU
 * (NesApuSound), stepped only where something changes, about 2.4 times a
 * pulse at full volume, low-pass filtered at about 2 kHz.
 *
 * Limits: the CRC is not checked (no image has a wrong one); a disk is
 * never protected.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_NES_NES_FDS_H
#define EMU_NES_NES_FDS_H

#include "emu/nes/nes_cart.h"

CORE_EXTERN_C_BEGIN

#define NES_FDS_SIDE      65500u   /* a side's bytes in a file */
#define NES_FDS_BIOS_SIZE 0x2000u
#define NES_FDS_SWAP      0x180000u   /* CPU cycles a disk is out while a side is changed */

/* The good dumps of the BIOS (emu_rom_listed): MAME's RP2C33-01, RP2C33A-01A and RP2C33A-02
 * (the Twin Famicom's). */
extern const char nes_fds_bios[];

extern const NesMapper nes_mapper_fds;

/* Whether `bytes` are a disk (fwNES's header, or a side's first block). */
bool nes_fds_is_disk(const uint8_t *bytes, size_t size);

/* The RAM adapter with the BIOS `bios` and the disk `disk` (a file's bytes), side 1A in.
 * False with why in `error` (not a disk, a side without its first block, a BIOS not of 8
 * KB). The bytes are copied. */
CoreStatus nes_fds_open(NesCart *cart, const uint8_t *bios, size_t bios_size,
                        const uint8_t *disk, size_t size, CoreError *error);

/* The disk's sides; the side in the drive (-1: none). */
CORE_INLINE unsigned nes_fds_sides(const NesCart *cart)
{
    return cart->disk.sides;
}

CORE_INLINE int nes_fds_side(const NesCart *cart)
{
    return cart->disk.side;
}

/* At `cycle`: the disk out (`side` -1), or side `side` in NES_FDS_SWAP cycles after it went
 * out (at once if it was out long enough). */
void nes_fds_insert(NesCart *cart, int side, uint64_t cycle);

/* The disk as a file (its sides' blocks, no header), malloc'ed: what it holds now. */
uint8_t *nes_fds_image(const NesCart *cart, size_t *size);

CORE_EXTERN_C_END

#endif /* EMU_NES_NES_FDS_H */
