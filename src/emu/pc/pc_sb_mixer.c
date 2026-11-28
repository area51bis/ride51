/*
 * emu/pc/pc_sb_mixer.c - The Sound Blasters' mixers: the SB Pro's CT1345
 * and the SB16's CT1745 (pc_sb.h has what they do).
 */
#include "emu/pc/pc_sb_internal.h"

#include <string.h>

/* 2 dB a step of 5-bit volumes, 31 the loudest, x 4096. */
static const int32_t VOLUME[32] = {
    3, 4, 5, 6, 8, 10, 13, 16, 21, 26, 33, 41, 52, 65, 82, 103,
    130, 163, 205, 259, 326, 410, 516, 649, 817, 1029, 1295, 1631, 2053, 2584, 3254, 4096,
};

/* A 4-bit volume (the SB Pro's nibbles) as 5 bits. */
static unsigned five_bits(unsigned nibble)
{
    return (nibble & 15) << 1 | (nibble & 15) >> 3;
}

/* The SB16's left and right registers of a volume and the SB Pro's
 * register for it (nibbles: left high, right low). */
typedef struct Volume {
    uint8_t pro, left, right;
} Volume;

enum { V_MASTER, V_VOICE, V_FM, V_CD, V_LINE };

static const Volume VOLUMES[] = {
    { 0x22, 0x30, 0x31 }, { 0x04, 0x32, 0x33 }, { 0x26, 0x34, 0x35 }, { 0x28, 0x36, 0x37 },
    { 0x2E, 0x38, 0x39 },
};

/* Volume `v` of side `side` in 5 bits. */
static unsigned level(const PcSb *sb, unsigned v, unsigned side)
{
    const Volume *vol = &VOLUMES[v];
    if (sb->info->mixer == PC_SB_MIXER_16) {
        return sb->mixer[side ? vol->right : vol->left] >> 3;
    }
    return five_bits(side ? sb->mixer[vol->pro] : sb->mixer[vol->pro] >> 4);
}

static int32_t gain(const PcSb *sb, unsigned v, unsigned side)
{
    if (sb->info->mixer == PC_SB_MIXER_NONE) {
        return 4096;
    }
    return VOLUME[level(sb, v, side)] * VOLUME[level(sb, V_MASTER, side)] / 4096;
}

static void update_gains(PcSb *sb)
{
    unsigned side;
    for (side = 0; side < 2; side++) {
        sb->voice_gain[side] = gain(sb, V_VOICE, side);
    }
}

void pc_sb_fm_gain(const PcSb *sb, int32_t out[2])
{
    out[0] = gain(sb, V_FM, 0);
    out[1] = gain(sb, V_FM, 1);
}

/* ---- The SB16's interrupt and DMA selects ------------------------------------ */

static const uint8_t IRQ_LINES[4] = { 2, 5, 7, 10 };

static uint8_t irq_select(unsigned irq)
{
    unsigned i;
    for (i = 0; i < 4; i++) {
        if (IRQ_LINES[i] == irq) {
            return (uint8_t)(1u << i);
        }
    }
    return 0;
}

static void apply_irq_select(PcSb *sb)
{
    unsigned i;
    for (i = 0; i < 4; i++) {
        if (sb->mixer[0x80] & (1u << i)) {
            pc_sb_set_irq_line(sb, IRQ_LINES[i]);
            return;
        }
    }
}

/* 81h: bits 0, 1, 3 the 8-bit channel, 5, 6, 7 the 16-bit one (none: the
 * 8-bit one does both). */
static void apply_dma_select(PcSb *sb)
{
    unsigned v = sb->mixer[0x81], dma8 = sb->dma8, dma16;
    dma8 = v & 0x02 ? 1 : v & 0x01 ? 0 : v & 0x08 ? 3 : dma8;
    dma16 = v & 0x20 ? 5 : v & 0x40 ? 6 : v & 0x80 ? 7 : dma8;
    pc_sb_set_dma(sb, dma8, dma16);
}

/* ---- Registers -------------------------------------------------------------------- */

void pc_sb_mixer_reset(PcSb *sb)
{
    size_t i;
    pc_sb_mixed_now(sb);
    memset(sb->mixer, 0, sizeof(sb->mixer));
    for (i = 0; i < CORE_ARRAY_COUNT(VOLUMES) && i <= V_FM; i++) {   /* master, voice, FM */
        sb->mixer[VOLUMES[i].pro] = 0xFF;
        sb->mixer[VOLUMES[i].left] = sb->mixer[VOLUMES[i].right] = 0xF8;
    }
    if (sb->info->mixer == PC_SB_MIXER_16) {
        sb->mixer[0x3C] = 0x1F;   /* every output switch on */
        sb->mixer[0x44] = sb->mixer[0x45] = sb->mixer[0x46] = sb->mixer[0x47] = 0x80;
        sb->mixer[0x80] = irq_select(sb->info->irq);
        sb->mixer[0x81] = (uint8_t)(1u << sb->info->dma8 | 1u << sb->info->dma16);
    }
    update_gains(sb);
}

/* The SB Pro's register `reg` on the SB16: the nibbles of the two 5-bit
 * registers' top bits. */
static const Volume *pro_volume(unsigned reg)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(VOLUMES); i++) {
        if (VOLUMES[i].pro == reg) {
            return &VOLUMES[i];
        }
    }
    return NULL;
}

uint8_t pc_sb_mixer_read(const PcSb *sb, unsigned reg)
{
    const Volume *vol = pro_volume(reg);
    if (sb->info->mixer != PC_SB_MIXER_16) {
        return sb->mixer[reg];
    }
    if (vol != NULL) {
        return (uint8_t)((sb->mixer[vol->left] & 0xF0) | sb->mixer[vol->right] >> 4);
    }
    if (reg == 0x82) {
        return (uint8_t)(sb->pending | 0x20);   /* interrupts pending; an SB16 */
    }
    return sb->mixer[reg];
}

void pc_sb_mixer_write(PcSb *sb, unsigned reg, uint8_t value)
{
    const Volume *vol = pro_volume(reg);
    pc_sb_mixed_now(sb);
    if (reg == 0x00) {
        pc_sb_mixer_reset(sb);
        return;
    }
    if (sb->info->mixer == PC_SB_MIXER_16 && vol != NULL) {
        sb->mixer[vol->left] = (uint8_t)((value & 0xF0) | 0x08);
        sb->mixer[vol->right] = (uint8_t)((value << 4) | 0x08);
    } else if (sb->info->mixer == PC_SB_MIXER_16 && reg == 0x82) {
        return;   /* read-only */
    }
    sb->mixer[reg] = value;
    if (sb->info->mixer == PC_SB_MIXER_16 && reg == 0x80) {
        apply_irq_select(sb);
    } else if (sb->info->mixer == PC_SB_MIXER_16 && reg == 0x81) {
        apply_dma_select(sb);
    }
    update_gains(sb);
}
