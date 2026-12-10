/*
 * emu/msx/msx_slot.h - What a slot holds, as the machine maps it (16 §1,
 * D-098).
 *
 * A slot (a primary slot, or a secondary one of an expanded slot) is seen
 * by the CPU in 8 KB halves of its 16 KB pages (the mappers' banks are
 * 8 KB): for each, where its bytes are read and written, and whether the
 * device wants the accesses there (a mapper's registers, a disk
 * controller's).
 *
 * The bytes of half h are base[address & 3FFFh], base being the half's
 * first byte less (h & 1) x 8 KB, as the Z80 core indexes a 16 KB page
 * (msx_half_base): an odd half's block needs 8 KB of the same allocation
 * before it.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_MSX_MSX_SLOT_H
#define EMU_MSX_MSX_SLOT_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define MSX_HALVES    8u
#define MSX_HALF_SIZE 0x2000u
#define MSX_PAGE_SIZE 0x4000u

/* MsxSlot.io's bits: the device takes these accesses in the half. */
#define MSX_IO_READ  0x01u
#define MSX_IO_WRITE 0x02u
#define MSX_IO_SUBSLOT 0x04u   /* the machine's: FFFFh of an expanded slot */

typedef struct MsxSlot {
    const uint8_t *read[MSX_HALVES];    /* msx_half_base's */
    uint8_t       *write[MSX_HALVES];   /* NULL: writes are not stored */
    uint8_t        io[MSX_HALVES];      /* MSX_IO_* */
    /* A read in a half with MSX_IO_READ: the byte, or -1 for the memory's. */
    int  (*read_io)(void *device, uint16_t address, EmuTime now);
    /* A write in a half with MSX_IO_WRITE; true if the slot's halves changed. */
    bool (*write_io)(void *device, uint16_t address, uint8_t value, EmuTime now);
    void          *device;
} MsxSlot;

/* Half `half`'s base for its 8 KB at `block`. */
CORE_INLINE const uint8_t *msx_half_base(const uint8_t *block, unsigned half)
{
    return block - (half & 1u) * MSX_HALF_SIZE;
}

CORE_INLINE uint8_t *msx_half_base_rw(uint8_t *block, unsigned half)
{
    return block - (half & 1u) * MSX_HALF_SIZE;
}

/* Every half reads `unmapped` (16 KB of FFh), nothing written, no device. */
void msx_slot_clear(MsxSlot *slot, const uint8_t *unmapped);

CORE_EXTERN_C_END

#endif /* EMU_MSX_MSX_SLOT_H */
