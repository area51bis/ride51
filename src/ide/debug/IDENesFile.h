/*
 * ide/debug/IDENesFile.h - The .nes file's layout (iNES) as the NES readers place code by it
 * in the target's PRG ROM space (D-110): IDECc65, IDEAsm6f.
 *
 * The 16-byte header, then a trainer when there is one (512 bytes the CPU sees at 7000h),
 * then the PRG ROM; the CPU sees the PRG ROM from 8000h, the mappers' finest banks 8 KB.
 */
#ifndef IDE_DEBUG_NES_FILE_H
#define IDE_DEBUG_NES_FILE_H

enum {
    IDE_INES_HEADER = 16,
    IDE_INES_TRAINER = 512,
    IDE_INES_TRAINER_AT = 0x7000,
    IDE_NES_PRG_BITS = 13,
    IDE_NES_PRG_FROM = 0x8000
};

#endif /* IDE_DEBUG_NES_FILE_H */
