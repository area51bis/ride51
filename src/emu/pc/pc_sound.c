/*
 * emu/pc/pc_sound.c - The machine's sound card: its ports, its FM chips,
 * its BLASTER.
 */
#include "emu/pc/pc_machine.h"

#include <stdio.h>
#include <string.h>

enum { FM_NONE, FM_OPL2, FM_DUAL, FM_OPL3 };

typedef struct Card {
    const char *name;
    int8_t      sb;   /* its PcSbModel, or -1 */
    uint8_t     fm;
} Card;

static const Card CARDS[PC_SOUND_CARD_COUNT] = {
    { "sb2", PC_SB_20, FM_OPL2 },   { "sbpro", PC_SB_PRO, FM_DUAL },
    { "sbpro2", PC_SB_PRO2, FM_OPL3 }, { "sb16", PC_SB_16, FM_OPL3 },
    { "adlib", -1, FM_OPL2 },      { "none", -1, FM_NONE },
};

/* The FM chips a port reaches. */
enum { CHIP_LEFT = 1, CHIP_RIGHT = 2 };

const char *pc_sound_card_name(PcSoundCard card)
{
    return card < PC_SOUND_CARD_COUNT ? CARDS[card].name : "";
}

bool pc_sound_card_parse(const char *name, PcSoundCard *card)
{
    unsigned i;
    for (i = 0; i < PC_SOUND_CARD_COUNT; i++) {
        if (strcmp(name, CARDS[i].name) == 0) {
            *card = (PcSoundCard)i;
            return true;
        }
    }
    return false;
}

static const Card *card_of(const PcMachine *m)
{
    return &CARDS[m->sound_card];
}

void pc_sound_blaster(const PcMachine *m, char out[32])
{
    const PcSb *sb = &m->sb;
    char high[8] = "";
    out[0] = '\0';
    if (card_of(m)->sb < 0) {
        return;
    }
    if (sb->dma16 != sb->dma8) {
        snprintf(high, sizeof(high), " H%u", sb->dma16);
    }
    snprintf(out, 32, "A%X I%u D%u%s T%c", PC_SB_BASE, sb->irq_line, sb->dma8, high,
             sb->info->type);
}

static void update_fm_gain(PcMachine *m)
{
    int32_t gain[2];
    pc_sb_fm_gain(&m->sb, gain);
    pc_opl_set_gain(&m->opl, gain);
    pc_opl_set_gain(&m->opl_right, gain);
}

void pc_sound_power_on(PcMachine *m)
{
    const Card *c;
    m->sound_card = m->config.sound_card;
    c = card_of(m);
    if (c->fm == FM_OPL3) {
        pc_opl_set_model(&m->opl, PC_OPL_OPL3, PC_OPL_BOTH);
    } else {
        pc_opl_set_model(&m->opl, PC_OPL_OPL2, c->fm == FM_DUAL ? PC_OPL_LEFT : PC_OPL_BOTH);
    }
    pc_opl_set_model(&m->opl_right, PC_OPL_OPL2, PC_OPL_RIGHT);
    pc_sb_set_model(&m->sb, c->sb >= 0 ? (PcSbModel)c->sb : PC_SB_20);
    update_fm_gain(m);
}

/* Which FM chips `port` reaches, and their port index (0-3); 0 for none. */
static unsigned fm_port(const PcMachine *m, uint16_t port, unsigned *index)
{
    unsigned fm = card_of(m)->fm, low = port & 0x0F;
    bool sb = card_of(m)->sb >= 0;
    if (port >= 0x388 && port <= 0x38B) {
        *index = fm == FM_OPL3 ? port - 0x388u : port & 1u;   /* the OPL2s see it twice */
        return fm == FM_NONE ? 0 : fm == FM_DUAL ? CHIP_LEFT | CHIP_RIGHT : CHIP_LEFT;
    }
    if (!sb) {
        return 0;
    }
    if (low == 8 || low == 9) {
        *index = low & 1;
        return fm == FM_DUAL ? CHIP_LEFT | CHIP_RIGHT : CHIP_LEFT;
    }
    if (low < 4 && fm == FM_OPL3) {
        *index = low;
        return CHIP_LEFT;
    }
    if (low < 4 && fm == FM_DUAL) {
        *index = low & 1;
        return low < 2 ? CHIP_LEFT : CHIP_RIGHT;
    }
    return 0;
}

uint8_t pc_sound_read(PcMachine *m, uint16_t port, bool take)
{
    unsigned index = 0, chips = fm_port(m, port, &index);
    if (chips != 0) {
        return pc_opl_read(chips & CHIP_LEFT ? &m->opl : &m->opl_right, index);
    }
    if (port >= 0x388 || card_of(m)->sb < 0) {
        return 0xFF;
    }
    return pc_sb_read(&m->sb, port & 0x0F, take);
}

void pc_sound_write(PcMachine *m, uint16_t port, uint8_t value)
{
    unsigned index = 0, chips = fm_port(m, port, &index);
    if (chips & CHIP_LEFT) {
        pc_opl_write(&m->opl, index, value);
    }
    if (chips & CHIP_RIGHT) {
        pc_opl_write(&m->opl_right, index, value);
    }
    if (chips != 0 || port >= 0x388 || card_of(m)->sb < 0) {
        return;
    }
    pc_sb_write(&m->sb, port & 0x0F, value);
    if ((port & 0x0F) == 0x5) {
        update_fm_gain(m);   /* the mixer's volumes */
    }
}
