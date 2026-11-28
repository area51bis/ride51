/*
 * emu/pc/pc_sb_internal.h - What the Sound Blaster's DSP (pc_sb.c) and its
 * mixers (pc_sb_mixer.c) share.
 */
#ifndef EMU_PC_PC_SB_INTERNAL_H
#define EMU_PC_PC_SB_INTERNAL_H

#include "emu/pc/pc_sb.h"

/* The DAC mixed up to now (before its volume changes). */
void pc_sb_mixed_now(PcSb *sb);

/* The card's interrupt line and DMA channels (the SB16's mixer moves them). */
void pc_sb_set_irq_line(PcSb *sb, unsigned irq);
void pc_sb_set_dma(PcSb *sb, unsigned dma8, unsigned dma16);

/* The mixer: its values at reset, a register read and written. */
void    pc_sb_mixer_reset(PcSb *sb);
uint8_t pc_sb_mixer_read(const PcSb *sb, unsigned reg);
void    pc_sb_mixer_write(PcSb *sb, unsigned reg, uint8_t value);

#endif /* EMU_PC_PC_SB_INTERNAL_H */
