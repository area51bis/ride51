/*
 * emu/pc/pc_sb.c - The Sound Blaster family's DSP and DAC (the mixers are
 * pc_sb_mixer.c's).
 */
#include "emu/pc/pc_sb_internal.h"

#include <string.h>

#define DAC_GAIN 100   /* a full-scale 8-bit sample (x 256) near the OPL's level */

static const PcSbInfo INFO[PC_SB_MODEL_COUNT] = {
    { 2, 1, PC_SB_MIXER_NONE, 7, 1, 1, '3' },   /* SB 2.0 */
    { 3, 0, PC_SB_MIXER_PRO, 7, 1, 1, '2' },    /* SB Pro */
    { 3, 2, PC_SB_MIXER_PRO, 7, 1, 1, '4' },    /* SB Pro 2 */
    { 4, 5, PC_SB_MIXER_16, 5, 1, 5, '6' },     /* SB16 */
};

const PcSbInfo *pc_sb_info(PcSbModel model)
{
    return &INFO[model < PC_SB_MODEL_COUNT ? model : PC_SB_20];
}

enum { PCM8, ADPCM4, ADPCM3, ADPCM2, SILENCE };   /* what a transfer's bytes hold */

/* ---- ADPCM ------------------------------------------------------------------- */

/* Creative's ADPCM: each code moves the last sample by a step of its row,
 * up or down by the sign bit; the row grows on large codes and shrinks on
 * zero. A byte holds 2 codes of 4 bits, 3 of 2.6 (the last one shifted) or
 * 4 of 2, from its high bits. */
typedef struct Adpcm {
    uint8_t bits, rows, grow_at, samples;
    uint8_t shift[4], mask[4], lshift[4];
    uint8_t step[6][8];
} Adpcm;

static const Adpcm ADPCM[3] = {
    { 4, 4, 5, 2, { 4, 0 }, { 0xF, 0xF }, { 0, 0 },
      { { 0, 1, 2, 3, 4, 5, 6, 7 }, { 1, 3, 5, 7, 9, 11, 13, 15 },
        { 2, 6, 10, 14, 18, 22, 26, 30 }, { 4, 12, 20, 28, 36, 44, 52, 60 } } },
    { 3, 5, 3, 3, { 5, 2, 0 }, { 7, 7, 3 }, { 0, 0, 1 },
      { { 0, 1, 2, 3 }, { 1, 3, 5, 7 }, { 2, 6, 10, 14 }, { 4, 12, 20, 28 },
        { 5, 15, 25, 35 } } },
    { 2, 6, 1, 4, { 6, 4, 2, 0 }, { 3, 3, 3, 3 }, { 0, 0, 0, 0 },
      { { 0, 1 }, { 1, 3 }, { 2, 6 }, { 4, 12 }, { 8, 24 }, { 16, 48 } } }
};

static uint8_t adpcm_sample(PcSbTransfer *x)
{
    const Adpcm *a = &ADPCM[x->format - ADPCM4];
    unsigned i = x->index;
    unsigned code = (unsigned)((x->unit >> a->shift[i]) & a->mask[i]) << a->lshift[i];
    unsigned magnitude = code & ((1u << (a->bits - 1)) - 1);
    int step = a->step[x->adpcm_row][magnitude];
    int v = x->adpcm_value + (code >> (a->bits - 1) ? -step : step);
    x->adpcm_value = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    if (magnitude >= a->grow_at && x->adpcm_row + 1u < a->rows) {
        x->adpcm_row++;
    } else if (magnitude == 0 && x->adpcm_row > 0) {
        x->adpcm_row--;
    }
    return x->adpcm_value;
}

/* ---- The DAC ----------------------------------------------------------------- */

static uint64_t position(const PcSb *sb, EmuTime t)
{
    return emu_muldiv(t, (uint64_t)EMU_SOUND_RATE << 16, sb->master_hz, false);
}

/* The DAC's output up to `pos` (in 1/65536 frames): each frame gets each
 * side's level times its share of the time. */
static void mix_until(PcSb *sb, uint64_t pos)
{
    bool on = sb->speaker || sb->info->major >= 4;   /* the SB16's output stays on */
    int32_t level[2];
    uint64_t from = sb->cursor, base = sb->sound->base << 16;
    unsigned side;
    if (pos <= from) {
        return;
    }
    sb->cursor = pos;
    for (side = 0; side < 2; side++) {
        level[side] = on ? (int32_t)((int64_t)sb->dac[side] * DAC_GAIN / 256 *
                                     sb->voice_gain[side] / 4096) : 0;
    }
    if ((level[0] == 0 && level[1] == 0) || !emu_sound_on(sb->sound)) {
        return;
    }
    from = from > base ? from : base;
    while (from < pos) {
        uint64_t frame = from >> 16, end = (frame + 1) << 16;
        int32_t *mix = emu_sound_at(sb->sound, frame);
        end = end < pos ? end : pos;
        for (side = 0; side < 2; side++) {
            mix[side] += (int32_t)((int64_t)level[side] * (int64_t)(end - from) / 65536);
        }
        from = end;
    }
}

/* The DAC's sides (`sides`: bit 0 left, bit 1 right) take `value` from `at`. */
static void set_dac(PcSb *sb, EmuTime at, unsigned sides, int16_t value)
{
    mix_until(sb, position(sb, at));
    if (sides & 1) {
        sb->dac[0] = value;
    }
    if (sides & 2) {
        sb->dac[1] = value;
    }
}

void pc_sb_mixed_now(PcSb *sb)
{
    mix_until(sb, position(sb, emu_sched_now(sb->sched)));
}

/* ---- Interrupts and the output queue -------------------------------------------- */

void pc_sb_set_irq_line(PcSb *sb, unsigned irq)
{
    if (irq == sb->irq_line) {
        return;
    }
    if (sb->pending) {
        sb->irq(sb->irq_user, sb->irq_line, false);
        sb->irq(sb->irq_user, irq, true);
    }
    sb->irq_line = irq;
}

/* The 8-bit (bit 0) or 16-bit (bit 1) interrupt. */
static void raise_irq(PcSb *sb, unsigned bit)
{
    if (!sb->pending) {
        sb->irq(sb->irq_user, sb->irq_line, true);
    }
    sb->pending |= (uint8_t)bit;
}

static void acknowledge(PcSb *sb, unsigned bit)
{
    if (sb->pending & bit) {
        sb->pending &= (uint8_t)~bit;
        if (!sb->pending) {
            sb->irq(sb->irq_user, sb->irq_line, false);
        }
    }
}

static void put(PcSb *sb, uint8_t v)
{
    if (sb->out_count < PC_SB_OUT) {
        sb->out[(sb->out_head + sb->out_count) % PC_SB_OUT] = v;
        sb->out_count++;
    }
}

/* ---- Transfers ------------------------------------------------------------------- */

static EmuTime sample_time(const PcSbTransfer *x, uint64_t k)
{
    return x->t0 + emu_muldiv(k, x->period_num, x->period_den, true);
}

/* From now on, counting samples from the next one. */
static void reanchor(PcSbTransfer *x, EmuTime t)
{
    x->t0 = t;
    x->k = 0;
}

/* The period: the SB16's rate in Hz, or the time constant's. */
static void set_rate(PcSb *sb)
{
    if (sb->rate != 0) {
        sb->xfer.period_num = sb->master_hz;
        sb->xfer.period_den = sb->rate;
    } else {
        sb->xfer.period_num = sb->master_hz * (256u - sb->time_constant);
        sb->xfer.period_den = 1000000u;
    }
}

static void stop(PcSb *sb)
{
    sb->xfer.active = false;
    pc_dma_request(sb->dma, sb->xfer.channel, false);
    emu_sched_cancel(sb->sched, sb->event);
}

static unsigned irq_bit(const PcSbTransfer *x)
{
    return x->wide ? 2u : 1u;
}

/* The block's last byte was fetched: the interrupt, and the next block of
 * an auto-initialized transfer; a single-cycle one ends when that byte has
 * been played. */
static void block_end(PcSb *sb)
{
    PcSbTransfer *x = &sb->xfer;
    raise_irq(sb, irq_bit(x));
    if (x->auto_init && !x->exit_auto) {
        x->left = x->reload;
    } else {
        sb->high_speed = false;
        pc_dma_request(sb->dma, x->channel, false);
    }
}

/* The next unit of the transfer (a byte, or a word on a 16-bit channel);
 * false while the DMA channel gives none. */
static bool fetch(PcSb *sb)
{
    PcSbTransfer *x = &sb->xfer;
    uint8_t b[2] = { 0x80, 0x00 };   /* what input writes, and silence */
    size_t size = x->wide ? 2 : 1;
    if (x->format != SILENCE && pc_dma_transfer(sb->dma, x->channel, b, size) < size) {
        return false;
    }
    x->unit = (uint16_t)(b[0] | (unsigned)b[1] << 8);
    x->index = 0;
    x->count = (uint8_t)(x->format >= ADPCM4 && x->format <= ADPCM2 && !x->reference
                             ? ADPCM[x->format - ADPCM4].samples : 1);
    x->left--;
    return true;
}

/* The next sample as signed 16 bits. */
static int16_t sample_value(PcSbTransfer *x)
{
    unsigned v = x->unit;
    if (x->reference) {   /* ADPCM's first byte: a sample as it is */
        x->reference = false;
        x->adpcm_value = (uint8_t)v;
        x->adpcm_row = 0;
    } else if (x->format >= ADPCM4 && x->format <= ADPCM2) {
        v = adpcm_sample(x);
    }
    if (x->wide) {
        return (int16_t)(x->is_signed ? v : v ^ 0x8000u);
    }
    return (int16_t)(((x->is_signed ? v ^ 0x80u : v) & 0xFF) * 256u - 32768);
}

/* A sample period's output: the SB16's stereo frame, the SB Pro's next
 * side, or both sides. */
static void play(PcSb *sb, EmuTime at, const int16_t *v, unsigned units)
{
    if (units == 2) {
        set_dac(sb, at, 1, v[0]);
        set_dac(sb, at, 2, v[1]);
    } else if (sb->info->mixer == PC_SB_MIXER_PRO && (sb->mixer[0x0E] & 0x02)) {
        set_dac(sb, at, sb->right_next ? 2 : 1, v[0]);
        sb->right_next = !sb->right_next;
    } else {
        set_dac(sb, at, 3, v[0]);
    }
}

/* The transfer up to `now`: every sample due is fetched and played. */
static void catch_up(PcSb *sb, EmuTime now)
{
    PcSbTransfer *x = &sb->xfer;
    uint64_t due;
    if (!x->active || x->paused) {
        return;
    }
    if (x->starved) {   /* try again from now */
        x->starved = false;
        reanchor(x, now);
    }
    if (now < x->t0) {
        return;
    }
    due = emu_muldiv(now - x->t0, x->period_den, x->period_num, false) + 1;
    while (x->active && x->k < due) {
        EmuTime at = sample_time(x, x->k);
        unsigned units = x->stereo ? 2 : 1, u;
        int16_t v[2];
        bool last = false;
        for (u = 0; u < units; u++) {
            if (x->index >= x->count) {
                if (x->left == 0) {   /* a single-cycle transfer played out */
                    stop(sb);
                    return;
                }
                if (!fetch(sb)) {
                    x->starved = true;
                    return;
                }
                last = last || x->left == 0;
            }
            v[u] = x->to_memory ? 0 : sample_value(x);
            x->index++;
        }
        if (!x->to_memory) {
            play(sb, at, v, units);
        }
        x->k++;
        if (last) {
            block_end(sb);
        }
    }
}

/* The event at the fetch of the block's last byte, or when a finished
 * single-cycle transfer has played that byte. */
static void schedule(PcSb *sb)
{
    PcSbTransfer *x = &sb->xfer;
    uint64_t samples = (uint64_t)(x->count - x->index), per_byte;
    if (!x->active || x->paused || x->starved) {
        emu_sched_cancel(sb->sched, sb->event);
        return;
    }
    if (x->left > 0) {
        per_byte = x->format >= ADPCM4 && x->format <= ADPCM2 ? ADPCM[x->format - ADPCM4].samples
                                                              : 1;
        samples += (x->left - 1) * per_byte;
        if (x->reference && x->left > 1) {
            samples -= per_byte - 1;   /* the reference byte is one sample */
        }
    }
    samples /= x->stereo ? 2u : 1u;   /* the SB16's stereo: two units a period */
    emu_sched_at(sb->sched, sb->event, sample_time(x, x->k + samples));
}

static void sync_to(PcSb *sb, EmuTime now)
{
    catch_up(sb, now);
    if (sb->e2_pending) {
        sb->e2_pending = pc_dma_transfer(sb->dma, sb->dma8, &sb->e2_value, 1) == 0;
    }
    schedule(sb);
}

static void sync_now(PcSb *sb)
{
    sync_to(sb, emu_sched_now(sb->sched));
}

static void dma_sync(void *user)
{
    sync_now((PcSb *)user);
}

static void block_event(void *user, EmuTime when)
{
    sync_to((PcSb *)user, when);
}

static void render(void *user, uint64_t to)
{
    PcSb *sb = (PcSb *)user;
    catch_up(sb, emu_clock_time(&sb->sound->clock, to));
    schedule(sb);
    mix_until(sb, to << 16);
}

/* ---- DSP commands --------------------------------------------------------------- */

enum { T_LENGTH = 0x01, T_AUTO = 0x02, T_REFERENCE = 0x04, T_INPUT = 0x08, T_HIGH = 0x10 };

/* The transfers the commands start: the format and how. */
static const struct { uint8_t format, flags; } TRANSFERS[] = {
    { PCM8, T_LENGTH }, { PCM8, T_AUTO }, { PCM8, T_HIGH | T_AUTO }, { PCM8, T_HIGH },
    { PCM8, T_LENGTH | T_INPUT }, { PCM8, T_AUTO | T_INPUT },
    { PCM8, T_HIGH | T_AUTO | T_INPUT }, { PCM8, T_HIGH | T_INPUT },
    { ADPCM4, T_LENGTH }, { ADPCM4, T_LENGTH | T_REFERENCE }, { ADPCM4, T_AUTO | T_REFERENCE },
    { ADPCM3, T_LENGTH }, { ADPCM3, T_LENGTH | T_REFERENCE }, { ADPCM3, T_AUTO | T_REFERENCE },
    { ADPCM2, T_LENGTH }, { ADPCM2, T_LENGTH | T_REFERENCE }, { ADPCM2, T_AUTO | T_REFERENCE },
    { SILENCE, T_LENGTH }
};

enum {
    X_DMA8, X_AUTO8, X_HIGH_AUTO, X_HIGH, X_IN8, X_IN_AUTO, X_IN_HIGH_AUTO, X_IN_HIGH,
    X_ADPCM4, X_ADPCM4_REF, X_ADPCM4_AUTO, X_ADPCM3, X_ADPCM3_REF, X_ADPCM3_AUTO,
    X_ADPCM2, X_ADPCM2_REF, X_ADPCM2_AUTO, X_SILENCE
};

static unsigned param16(const PcSb *sb)
{
    return sb->params[0] | (unsigned)sb->params[1] << 8;
}

static void cmd_transfer(PcSb *sb, unsigned which)
{
    PcSbTransfer *x = &sb->xfer;
    unsigned flags = TRANSFERS[which].flags;
    EmuTime now = emu_sched_now(sb->sched);
    catch_up(sb, now);
    x->format = TRANSFERS[which].format;
    x->auto_init = (flags & T_AUTO) != 0;
    x->reference = (flags & T_REFERENCE) != 0;
    x->to_memory = (flags & T_INPUT) != 0;
    x->exit_auto = x->paused = x->starved = false;
    x->wide = x->is_signed = x->stereo = false;
    x->channel = sb->dma8;
    x->reload = sb->block;
    x->left = flags & T_LENGTH ? param16(sb) + 1 : sb->block;
    x->index = x->count = 0;
    x->active = true;
    sb->high_speed = (flags & T_HIGH) != 0;
    sb->right_next = false;
    set_rate(sb);
    reanchor(x, now);
    pc_dma_request(sb->dma, x->channel, x->format != SILENCE);
    sync_now(sb);
}

/* The SB16's B0h-BFh (16-bit) and C0h-CFh (8-bit): bit 3 input, bit 2
 * auto-initialized; the mode's bit 4 signed, bit 5 stereo; the length in
 * samples, both sides counted. */
static void cmd_transfer16(PcSb *sb, unsigned command)
{
    PcSbTransfer *x = &sb->xfer;
    unsigned mode = sb->params[0];
    EmuTime now = emu_sched_now(sb->sched);
    catch_up(sb, now);
    stop(sb);
    x->format = PCM8;
    x->wide = (command & 0xF0) == 0xB0;
    x->to_memory = (command & 0x08) != 0;
    x->auto_init = (command & 0x04) != 0;
    x->is_signed = (mode & 0x10) != 0;
    x->stereo = (mode & 0x20) != 0;
    x->reference = x->exit_auto = x->paused = x->starved = false;
    x->channel = x->wide ? sb->dma16 : sb->dma8;
    x->reload = x->left = (sb->params[1] | (uint32_t)sb->params[2] << 8) + 1u;
    x->index = x->count = 0;
    x->active = true;
    set_rate(sb);
    reanchor(x, now);
    pc_dma_request(sb->dma, x->channel, true);
    sync_now(sb);
}

/* 41h/42h: the SB16's rate in Hz, high byte first. */
static void cmd_rate(PcSb *sb, unsigned arg)
{
    PcSbTransfer *x = &sb->xfer;
    CORE_UNUSED(arg);
    catch_up(sb, emu_sched_now(sb->sched));
    if (x->active) {
        reanchor(x, sample_time(x, x->k));   /* the next sample keeps its time */
    }
    sb->rate = (uint32_t)sb->params[0] << 8 | sb->params[1];
    if (sb->rate == 0) {
        sb->rate = 1;
    }
    set_rate(sb);
    schedule(sb);
}

static void cmd_direct_dac(PcSb *sb, unsigned arg)
{
    EmuTime now = emu_sched_now(sb->sched);
    CORE_UNUSED(arg);
    catch_up(sb, now);
    set_dac(sb, now, 3, (int16_t)(sb->params[0] * 256 - 32768));
}

static void cmd_put(PcSb *sb, unsigned value)
{
    put(sb, (uint8_t)value);
}

static void cmd_time_constant(PcSb *sb, unsigned arg)
{
    PcSbTransfer *x = &sb->xfer;
    CORE_UNUSED(arg);
    catch_up(sb, emu_sched_now(sb->sched));
    if (x->active) {
        reanchor(x, sample_time(x, x->k));   /* the next sample keeps its time */
    }
    sb->time_constant = sb->params[0];
    sb->rate = 0;
    set_rate(sb);
    schedule(sb);
}

static void cmd_block(PcSb *sb, unsigned arg)
{
    CORE_UNUSED(arg);
    sb->block = param16(sb) + 1u;
}

static void cmd_speaker(PcSb *sb, unsigned on)
{
    EmuTime now = emu_sched_now(sb->sched);
    catch_up(sb, now);
    mix_until(sb, position(sb, now));
    sb->speaker = on != 0;
}

static void cmd_speaker_status(PcSb *sb, unsigned arg)
{
    CORE_UNUSED(arg);
    put(sb, sb->speaker ? 0xFF : 0x00);
}

static void cmd_pause(PcSb *sb, unsigned arg)
{
    CORE_UNUSED(arg);
    catch_up(sb, emu_sched_now(sb->sched));
    sb->xfer.paused = sb->xfer.active;
    schedule(sb);
}

static void cmd_continue(PcSb *sb, unsigned arg)
{
    CORE_UNUSED(arg);
    if (sb->xfer.paused) {
        sb->xfer.paused = false;
        reanchor(&sb->xfer, emu_sched_now(sb->sched));
        sync_now(sb);
    }
}

static void cmd_exit_auto(PcSb *sb, unsigned arg)
{
    CORE_UNUSED(arg);
    sb->xfer.exit_auto = true;
}

static void cmd_invert(PcSb *sb, unsigned arg)
{
    CORE_UNUSED(arg);
    put(sb, (uint8_t)~sb->params[0]);
}

static void cmd_version(PcSb *sb, unsigned arg)
{
    CORE_UNUSED(arg);
    put(sb, sb->info->major);
    put(sb, sb->info->minor);
}

/* E2h: a byte made from the argument and a running value, written by DMA
 * (Creative's drivers check the DMA channel with it). */
static void cmd_dma_id(PcSb *sb, unsigned arg)
{
    static const int16_t STEP[4][9] = {
        {  0x01, -0x02, -0x04,  0x08, -0x10,  0x20,  0x40, -0x80, -106 },
        { -0x01,  0x02, -0x04,  0x08,  0x10, -0x20,  0x40, -0x80,  165 },
        { -0x01,  0x02,  0x04, -0x08,  0x10, -0x20, -0x40,  0x80, -151 },
        {  0x01, -0x02,  0x04, -0x08, -0x10,  0x20, -0x40,  0x80,   90 }
    };
    const int16_t *step = STEP[sb->e2_count % 4];
    int v = sb->e2_value;
    unsigned i;
    CORE_UNUSED(arg);
    for (i = 0; i < 8; i++) {
        v += (sb->params[0] >> i & 1) ? step[i] : 0;
    }
    sb->e2_value = (uint8_t)(v + step[8]);
    sb->e2_count++;
    sb->e2_pending = true;
    sync_now(sb);
}

static void cmd_test_write(PcSb *sb, unsigned arg)
{
    CORE_UNUSED(arg);
    sb->test = sb->params[0];
}

static void cmd_test_read(PcSb *sb, unsigned arg)
{
    CORE_UNUSED(arg);
    put(sb, sb->test);
}

/* F2h: the 8-bit interrupt (arg 1); F3h: the 16-bit one (2). */
static void cmd_irq(PcSb *sb, unsigned bit)
{
    raise_irq(sb, bit);
}

typedef struct DspCommand {
    uint8_t params, arg;
    void  (*fn)(PcSb *sb, unsigned arg);
    uint8_t since;   /* the DSP's major version that has it (0: every one) */
} DspCommand;

#define SB16 4
#define T16(c) [c] = { 3, c, cmd_transfer16, SB16 }

static const DspCommand COMMANDS[256] = {
    T16(0xB0), T16(0xB2), T16(0xB4), T16(0xB6), T16(0xB8), T16(0xBA), T16(0xBC), T16(0xBE),
    T16(0xC0), T16(0xC2), T16(0xC4), T16(0xC6), T16(0xC8), T16(0xCA), T16(0xCC), T16(0xCE),
    [0x41] = { 2, 0, cmd_rate, SB16 },          [0x42] = { 2, 0, cmd_rate, SB16 },
    [0xD5] = { 0, 0, cmd_pause, SB16 },         [0xD6] = { 0, 0, cmd_continue, SB16 },
    [0xD9] = { 0, 0, cmd_exit_auto, SB16 },     [0xF3] = { 0, 2, cmd_irq, SB16 },
    [0x10] = { 1, 0, cmd_direct_dac },
    [0x14] = { 2, X_DMA8, cmd_transfer },        [0x1C] = { 0, X_AUTO8, cmd_transfer },
    [0x90] = { 0, X_HIGH_AUTO, cmd_transfer },   [0x91] = { 0, X_HIGH, cmd_transfer },
    [0x24] = { 2, X_IN8, cmd_transfer },         [0x2C] = { 0, X_IN_AUTO, cmd_transfer },
    [0x98] = { 0, X_IN_HIGH_AUTO, cmd_transfer }, [0x99] = { 0, X_IN_HIGH, cmd_transfer },
    [0x74] = { 2, X_ADPCM4, cmd_transfer },      [0x75] = { 2, X_ADPCM4_REF, cmd_transfer },
    [0x7D] = { 0, X_ADPCM4_AUTO, cmd_transfer },
    [0x76] = { 2, X_ADPCM3, cmd_transfer },      [0x77] = { 2, X_ADPCM3_REF, cmd_transfer },
    [0x7F] = { 0, X_ADPCM3_AUTO, cmd_transfer },
    [0x16] = { 2, X_ADPCM2, cmd_transfer },      [0x17] = { 2, X_ADPCM2_REF, cmd_transfer },
    [0x1F] = { 0, X_ADPCM2_AUTO, cmd_transfer },
    [0x80] = { 2, X_SILENCE, cmd_transfer },
    [0x20] = { 0, 0x80, cmd_put },               /* direct input: silence */
    [0x40] = { 1, 0, cmd_time_constant },        [0x48] = { 2, 0, cmd_block },
    [0xD0] = { 0, 0, cmd_pause },                [0xD4] = { 0, 0, cmd_continue },
    [0xD1] = { 0, 1, cmd_speaker },              [0xD3] = { 0, 0, cmd_speaker },
    [0xD8] = { 0, 0, cmd_speaker_status },       [0xDA] = { 0, 0, cmd_exit_auto },
    [0xE0] = { 1, 0, cmd_invert },               [0xE1] = { 0, 0, cmd_version },
    [0xE2] = { 1, 0, cmd_dma_id },
    [0xE4] = { 1, 0, cmd_test_write },           [0xE8] = { 0, 0, cmd_test_read },
    [0xF2] = { 0, 1, cmd_irq },                  [0xF8] = { 0, 0x00, cmd_put },
};

static void dsp_write(PcSb *sb, uint8_t v)
{
    const DspCommand *c;
    if (sb->high_speed) {
        return;   /* in high-speed mode only a reset is heard */
    }
    if (sb->got < sb->need) {
        sb->params[sb->got++] = v;
    } else {
        bool has = COMMANDS[v].fn != NULL && sb->info->major >= COMMANDS[v].since;
        sb->command = v;
        sb->got = 0;
        sb->need = has ? COMMANDS[v].params : 0;
        if (!has) {
            return;
        }
    }
    if (sb->got == sb->need) {
        c = &COMMANDS[sb->command];
        sb->need = sb->got = 0;
        c->fn(sb, c->arg);
    }
}

/* The DSP stops what it does (a write of 1 to the reset port). */
static void dsp_reset(PcSb *sb)
{
    EmuTime now = emu_sched_now(sb->sched);
    catch_up(sb, now);
    mix_until(sb, position(sb, now));
    stop(sb);
    acknowledge(sb, 3);
    sb->high_speed = sb->speaker = false;
    sb->need = sb->got = 0;
    sb->out_count = 0;
    sb->dac[0] = sb->dac[1] = 0;
    sb->right_next = false;
}

/* ---- Interface ------------------------------------------------------------------ */

void pc_sb_init(PcSb *sb, EmuSound *sound, EmuSched *sched, PcDma *dma, uint64_t master_hz,
                PcSbIrq irq, void *irq_user)
{
    memset(sb, 0, sizeof(*sb));
    sb->sound = sound;
    sb->sched = sched;
    sb->dma = dma;
    sb->master_hz = master_hz;
    sb->irq = irq;
    sb->irq_user = irq_user;
    sb->event = emu_sched_add(sched, "sb block", block_event, sb);
    emu_sound_add_source(sound, render, sb);
    sb->model = PC_SB_20;
    sb->info = pc_sb_info(PC_SB_20);
    pc_sb_reset(sb);
}

void pc_sb_set_model(PcSb *sb, PcSbModel model)
{
    pc_sb_mixed_now(sb);
    stop(sb);
    acknowledge(sb, 3);
    sb->model = model;
    sb->info = pc_sb_info(model);
    pc_sb_reset(sb);
}

void pc_sb_set_dma(PcSb *sb, unsigned dma8, unsigned dma16)
{
    sb->dma8 = dma8;
    sb->dma16 = dma16;
    pc_dma_attach(sb->dma, dma8, dma_sync, sb);
    pc_dma_attach(sb->dma, dma16, dma_sync, sb);
}

void pc_sb_reset(PcSb *sb)
{
    dsp_reset(sb);
    sb->resetting = sb->e2_pending = false;
    sb->time_constant = 0;
    sb->rate = 0;
    sb->block = 0x800;
    sb->e2_value = 0xAA;
    sb->e2_count = 0;
    sb->test = 0;
    sb->last_read = 0;
    memset(&sb->xfer, 0, sizeof(sb->xfer));
    sb->irq_line = sb->info->irq;
    pc_sb_set_dma(sb, sb->info->dma8, sb->info->dma16);
    sb->xfer.channel = sb->dma8;
    pc_sb_mixer_reset(sb);
    set_rate(sb);
}

uint8_t pc_sb_read(PcSb *sb, unsigned reg, bool take)
{
    switch (reg) {
    case 0x5:   /* the mixer's data */
        return sb->info->mixer != PC_SB_MIXER_NONE ? pc_sb_mixer_read(sb, sb->mixer_index)
                                                   : 0xFF;
    case 0xA:   /* read data */
        if (take && sb->out_count > 0) {
            sb->last_read = sb->out[sb->out_head];
            sb->out_head = (uint8_t)((sb->out_head + 1) % PC_SB_OUT);
            sb->out_count--;
            return sb->last_read;
        }
        return sb->out_count > 0 ? sb->out[sb->out_head] : sb->last_read;
    case 0xC:   /* write status: always ready */
        return 0x7F;
    case 0xE:   /* data available; acknowledges the 8-bit interrupt */
        if (take) {
            acknowledge(sb, 1);
        }
        return sb->out_count > 0 ? 0xFF : 0x7F;
    case 0xF:   /* the SB16's: acknowledges the 16-bit interrupt */
        if (take && sb->info->major >= SB16) {
            acknowledge(sb, 2);
        }
        return 0xFF;
    default:
        return 0xFF;
    }
}

void pc_sb_write(PcSb *sb, unsigned reg, uint8_t value)
{
    switch (reg) {
    case 0x4:
        sb->mixer_index = value;
        break;
    case 0x5:
        if (sb->info->mixer != PC_SB_MIXER_NONE) {
            pc_sb_mixer_write(sb, sb->mixer_index, value);
        }
        break;
    case 0x6:
        if (value & 1) {
            dsp_reset(sb);
            sb->resetting = true;
        } else if (sb->resetting) {
            sb->resetting = false;
            put(sb, 0xAA);
        }
        break;
    case 0xC:
        dsp_write(sb, value);
        break;
    default:
        break;
    }
}
