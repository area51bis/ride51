/*
 * emu/pc/pc_sound.h - The machine's sound card, whichever it is (07 §6,
 * D-058 step 5).
 *
 * Cards and what they have at 220h (and the FM ports at 388h):
 *   SB 2.0    DSP 2.01; its OPL2 at 2x8h-2x9h and 388h-389h
 *   SB Pro    DSP 3.00 and the CT1345 mixer; two OPL2s, the left at
 *             2x0h-2x1h, the right at 2x2h-2x3h, both at 2x8h-2x9h and
 *             388h-389h
 *   SB Pro 2  DSP 3.02 and the CT1345; an OPL3 at 2x0h-2x3h, 388h-38Bh
 *             and (array 0) 2x8h-2x9h
 *   SB16      DSP 4.05 and the CT1745; an OPL3 as the SB Pro 2's
 *   AdLib     an OPL2 at 388h-389h alone
 *   none      the PC speaker alone
 * The DSP and the mixer are pc_sb's; the FM chips are the machine's
 * `opl` (and `opl_right`, the SB Pro's second chip), their volume the
 * mixer's FM and master.
 */
#ifndef EMU_PC_PC_SOUND_H
#define EMU_PC_PC_SOUND_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

struct PcMachine;

typedef enum PcSoundCard {
    PC_SOUND_SB2,          /* PcConfig's zero */
    PC_SOUND_SBPRO,
    PC_SOUND_SBPRO2,
    PC_SOUND_SB16,
    PC_SOUND_ADLIB,
    PC_SOUND_NONE,
    PC_SOUND_CARD_COUNT
} PcSoundCard;

/* The card's name as options and menus give it ("sb2", "sbpro",
 * "sbpro2", "sb16", "adlib", "none"), and back (false if unknown). */
const char *pc_sound_card_name(PcSoundCard card);
bool        pc_sound_card_parse(const char *name, PcSoundCard *card);

/* The BLASTER variable's value for the card as it is now ("A220 I5 D1
 * H5 T6"), or "" when it has no Sound Blaster. */
void pc_sound_blaster(const struct PcMachine *machine, char out[32]);

/* Wires the card the configuration names (at power-on). */
void pc_sound_power_on(struct PcMachine *machine);

/* Ports 220h-22Fh and 388h-38Bh. */
uint8_t pc_sound_read(struct PcMachine *machine, uint16_t port, bool take);
void    pc_sound_write(struct PcMachine *machine, uint16_t port, uint8_t value);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_SOUND_H */
