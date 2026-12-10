/*
 * emu/nes/nes_mapper.h - What the mappers' files share: the banks (nes_cart.c), the VRCs'
 * IRQ (nes_konami.c), and the rows each file adds to nes_cart.c's table. Internal to
 * nescore.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_NES_NES_MAPPER_H
#define EMU_NES_NES_MAPPER_H

#include "emu/nes/nes_cart.h"

CORE_EXTERN_C_BEGIN

#define NES_SUB(n) (1u << (n))

/* The PRG's 8 KB slot `slot` (0-3: 8000h-E000h) shows 8 KB bank `bank`; `count` slots from
 * `slot` the bank of that many slots `bank`; `count` CHR pages (1 KB) from `page` the bank
 * of that many pages `bank`. */
void nes_prg_8k(NesCart *cart, unsigned slot, unsigned bank);
void nes_prg_banks(NesCart *cart, unsigned slot, unsigned count, unsigned bank);
void nes_chr_banks(NesCart *cart, unsigned page, unsigned count, unsigned bank);

/* The last PRG bank of `size` bytes. */
unsigned nes_prg_last(const NesCart *cart, uint32_t size);

/* A write to ROM the ROM's output fights (bus conflicts, when the cartridge has them). */
uint8_t nes_cart_conflict(const NesCart *cart, uint16_t address, uint8_t value);

/* Every mapper's start: the PRG and CHR as they come, the header's mirroring, the RAM on. */
void nes_mapper_start(NesCart *cart);

/* The VRCs' IRQ (NesVrcIrq): run to `cycle`, its control (VRC4's F002h, VRC6's F001h) and
 * its acknowledgement written at `cycle` (the cartridge's IRQ line set or taken away), the
 * cycle it sets the IRQ at. */
void     nes_vrc_irq_sync(NesVrcIrq *irq, uint64_t cycle, bool *line);
void     nes_vrc_irq_control(NesVrcIrq *irq, uint64_t cycle, uint8_t value, bool *line);
void     nes_vrc_irq_ack(NesVrcIrq *irq, bool *line);
uint64_t nes_vrc_irq_at(const NesVrcIrq *irq);

/* Konami's (nes_konami.c). */
extern const NesMapper nes_mapper_vrc4_21, nes_mapper_vrc2_22, nes_mapper_vrc4_23,
    nes_mapper_vrc4_25, nes_mapper_vrc6_24, nes_mapper_vrc6_26;

/* Sunsoft's (nes_sunsoft.c), Namco's (nes_namco.c). */
extern const NesMapper nes_mapper_fme7, nes_mapper_n163;

/* Nintendo's MMC5 (nes_mmc5.c). */
extern const NesMapper nes_mapper_mmc5;

CORE_EXTERN_C_END

#endif /* EMU_NES_NES_MAPPER_H */
