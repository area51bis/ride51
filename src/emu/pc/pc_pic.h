/*
 * emu/pc/pc_pic.h - The two cascaded 8259A interrupt controllers of the AT
 * (07 §1, D-048 step 2).
 *
 * Master at ports 20h-21h (IRQ 0-7), slave at A0h-A1h (IRQ 8-15) on the
 * master's IR2. Programmed as the 8259A is: ICW1-ICW4, mask (OCW1), EOI
 * and rotation (OCW2), special mask mode, poll and IRR/ISR reads (OCW3),
 * edge or level triggering, automatic EOI. An edge-triggered request goes
 * away if its line drops before it is acknowledged; acknowledging nothing
 * gives the spurious vector of IR7.
 *
 * Not emulated: the special fully nested mode (ICW4 bit 4) and buffered
 * mode, which change nothing a PC program can see on a single slave; the
 * 8080/8085 call mode.
 */
#ifndef EMU_PC_PC_PIC_H
#define EMU_PC_PC_PIC_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef struct PcPicChip {
    uint8_t irr, isr, imr;
    uint8_t lines;           /* input levels */
    uint8_t vector_base;     /* ICW2, low 3 bits clear */
    uint8_t icw3;
    uint8_t init_step;       /* 0: operating; 2, 3, 4: the ICW expected next */
    uint8_t lowest;          /* the IR with the lowest priority (rotation) */
    bool    need_icw4, single, level, auto_eoi, rotate_on_aeoi;
    bool    special_mask, read_isr, poll;
} PcPicChip;

typedef struct PcPic {
    PcPicChip chip[2];       /* master, slave */
    void     *user;
    void    (*intr)(void *user, bool asserted);   /* the master's INT output */
} PcPic;

void pc_pic_init(PcPic *pic, void (*intr)(void *user, bool asserted), void *user);

/* Power-on state: as the chips come out of reset, before the BIOS
 * initializes them. */
void pc_pic_reset(PcPic *pic);

/* Drives IRQ line `irq` (0-15). */
void pc_pic_set_irq(PcPic *pic, unsigned irq, bool level);

/* Interrupt acknowledge: the vector of the interrupt the CPU takes. */
uint8_t pc_pic_ack(PcPic *pic);

/* Port access: `chip` 0 or 1, `a0` the address bit (port 20h/A0h or
 * 21h/A1h). */
/* A read of the chip's port A0. With `take` false it only looks: the value
 * a read would give, and nothing changes (for debuggers). */
uint8_t pc_pic_read(PcPic *pic, unsigned chip, unsigned a0, bool take);
void    pc_pic_write(PcPic *pic, unsigned chip, unsigned a0, uint8_t value);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_PIC_H */
