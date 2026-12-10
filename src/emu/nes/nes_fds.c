/*
 * emu/nes/nes_fds.c - The Famicom Disk System (see nes_fds.h).
 *
 * Sources: NESdev's "Family Computer Disk System" and "FDS disk format" pages; Mesen's FDS
 * (the drive's timing, its order of things, the gaps of a side).
 */
#include "emu/nes/nes_fds.h"

#include "core/alloc.h"

#include <string.h>

#define RAM_SIZE     0x8000u
#define CHR_SIZE     0x2000u
#define HEADER_SIZE  16u
#define FIRST_GAP    (28300u / 8u)   /* a side's gap before its first block, in bytes */
#define BLOCK_GAP    (976u / 8u)     /* after each block */
#define MARK         0x80u           /* a block's start, after its gap */
#define CRC_SIZE     2u
#define START_DELAY  50000u          /* cycles from the side's start to its first byte */
#define BYTE_CYCLES  151u            /* from a byte to the next */
#define NEVER        NES_CART_NEVER

/* 4025h's bits. */
#define DRIVE_MOTOR  0x01u
#define DRIVE_RESET  0x02u
#define DRIVE_READ   0x04u
#define DRIVE_MIRROR 0x08u
#define DRIVE_CRC    0x10u
#define DRIVE_READY  0x40u
#define DRIVE_IRQ    0x80u

const char nes_fds_bios[] =
    "af5af53f66982e749643fdf8b2acbb7d4d3ed229 "   /* RP2C33-01 */
    "57fe1bdee955bb48d357e463ccbf129496930b62 "   /* RP2C33A-01A */
    "e4e41472c454f928e53eb10e0509bf7d1146ecc1";   /* RP2C33A-02, the Twin Famicom's */

static const char FIRST_BLOCK[] = "\x01*NINTENDO-HVC*";

/* ---- A side's blocks ------------------------------------------------------------ */

/* The length of the block of type `type` at a side's `bytes`, after a file header saying
 * `file_size` (0: none, the side ends). */
static uint32_t block_length(uint8_t type, uint32_t file_size)
{
    static const uint8_t LENGTHS[4] = { 56, 2, 16, 1 };   /* types 1-4; 4: and the data */
    if (type < 1u || type > 4u) {
        return 0;
    }
    return LENGTHS[type - 1u] + (type == 4u ? file_size : 0u);
}

/* A file header's size of its file (its bytes 13-14). */
static uint32_t file_size_of(const uint8_t *header)
{
    return (uint32_t)header[13] | (uint32_t)header[14] << 8;
}

static uint16_t crc_step(uint16_t crc, uint8_t value)
{
    unsigned bit;
    for (bit = 0; bit < 8u; bit++) {
        unsigned carry = crc & 1u;
        crc >>= 1;
        if (carry) {
            crc ^= 0x8408u;
        }
        if ((value >> bit) & 1u) {
            crc ^= 0x8000u;
        }
    }
    return crc;
}

/* A side (NES_FDS_SIDE bytes of blocks) as the drive reads it into `out` (NULL: only the
 * size): the gap, each block after its mark with its CRC and a gap. Its size. */
static uint32_t lay_side(const uint8_t *side, uint8_t *out)
{
    uint32_t at = 0, size = FIRST_GAP, file = 0;
    while (at < NES_FDS_SIDE) {
        uint32_t length = block_length(side[at], file), i;
        uint16_t crc = crc_step(0, MARK);
        if (length == 0 || at + length > NES_FDS_SIDE) {
            break;
        }
        if (side[at] == 3u) {
            file = file_size_of(side + at);
        }
        if (out != NULL) {
            out[size] = MARK;
            memcpy(out + size + 1u, side + at, length);
            for (i = 0; i < length; i++) {
                crc = crc_step(crc, side[at + i]);
            }
            crc = crc_step(crc_step(crc, 0), 0);
            out[size + 1u + length] = (uint8_t)crc;
            out[size + 2u + length] = (uint8_t)(crc >> 8);
        }
        size += 1u + length + CRC_SIZE + BLOCK_GAP;
        at += length;
    }
    return size;
}

/* The blocks of a side as the drive has it (`size` bytes) into `out` (NES_FDS_SIDE bytes,
 * zeroed): each after a mark, its CRC skipped. */
static void read_side(const uint8_t *raw, uint32_t size, uint8_t *out)
{
    uint32_t at = 0, to = 0, file = 0;
    for (;;) {
        uint32_t length;
        while (at < size && raw[at] != MARK) {
            at++;
        }
        if (++at >= size) {
            return;
        }
        length = block_length(raw[at], file);
        if (length == 0 || at + length > size || to + length > NES_FDS_SIDE) {
            return;
        }
        if (raw[at] == 3u) {
            file = file_size_of(raw + at);
        }
        memcpy(out + to, raw + at, length);
        to += length;
        at += length + CRC_SIZE;
    }
}

/* ---- The timer and the drive ---------------------------------------------------- */

static uint8_t *side_bytes(const NesCart *c)
{
    return c->disk.raw + (uint32_t)c->disk.side * c->disk.side_size;
}

/* Whether a disk is in the drive at `cycle`. */
static bool disk_in(const NesCart *c, uint64_t cycle)
{
    return c->disk.side >= 0 && cycle >= c->disk.in_at;
}

/* The timer up to `cycle`: its IRQ at 0, reloaded then (stopped unless it repeats). */
static void run_timer(NesFds *f, uint64_t cycle)
{
    uint64_t fire = f->counted + f->counter + 1u, period = f->reload + 1u;
    if (!f->timer_on || fire > cycle) {
        return;
    }
    f->timer_irq = true;
    f->counter = f->reload;
    f->timer_on = f->repeat;
    f->counted = fire + (f->repeat ? (cycle - fire) / period * period : 0u);
}

/* A byte under the head at `cycle`: read (once the gap before a block ends: its mark given
 * without an IRQ) or written (4024h's, or the CRC). The side's end stops the motor. */
static void drive_byte(NesCart *c)
{
    NesFds *f = &c->state.fds;
    uint8_t *side = side_bytes(c), data;
    bool irq = (f->control & DRIVE_IRQ) != 0, crc = (f->control & DRIVE_CRC) != 0;
    bool ready = (f->control & DRIVE_READY) != 0;
    f->scanning = true;
    if (!ready) {
        f->crc = 0;
    }
    if (f->control & DRIVE_READ) {
        data = side[f->position];
        if (!ready) {
            f->gap_ended = false;
        } else if (data != 0 && !f->gap_ended) {
            f->gap_ended = true;
            irq = false;
        }
        if (f->gap_ended) {
            f->transferred = true;
            f->read_data = data;
            f->disk_irq = f->disk_irq || irq;
        }
    } else {
        data = ready && !crc ? f->write_data : 0u;
        if (!crc) {
            f->transferred = true;
            f->disk_irq = f->disk_irq || irq;
            f->crc = crc_step(f->crc, data);
        } else {
            if (!f->last_crc) {
                f->crc = crc_step(crc_step(f->crc, 0), 0);
            }
            data = (uint8_t)f->crc;
            f->crc >>= 8;
        }
        side[f->position] = data;
        c->disk.written = true;
        f->gap_ended = false;
    }
    f->last_crc = crc;
    if (++f->position >= c->disk.side_size) {
        f->motor = false;
        f->end_of_head = true;
        f->scanning = false;
    } else {
        f->left = BYTE_CYCLES;
    }
}

/* The drive up to `cycle`: with the motor on and a disk in, the head to the side's start
 * (held there by a transfer reset before it scans), then its bytes. */
static void run_drive(NesCart *c, uint64_t cycle)
{
    NesFds *f = &c->state.fds;
    uint64_t at = f->drive_at;
    while (at < cycle) {
        if (!f->motor || c->disk.side < 0) {
            f->end_of_head = true;
            f->scanning = false;
            break;
        }
        if (!disk_in(c, at + 1u)) {
            f->end_of_head = true;
            f->scanning = false;
            if (c->disk.in_at > cycle) {
                break;
            }
            at = c->disk.in_at - 1u;
            continue;
        }
        if ((f->control & DRIVE_RESET) && !f->scanning) {
            break;
        }
        if (f->end_of_head) {
            f->end_of_head = false;
            f->position = 0;
            f->gap_ended = false;
            f->left = START_DELAY + 1u;
            at++;
            continue;
        }
        if (cycle - at < f->left) {
            f->left -= (uint32_t)(cycle - at);
            break;
        }
        at += f->left;
        drive_byte(c);
    }
    f->drive_at = cycle;
}

static void update_irq(NesCart *c)
{
    c->irq = c->state.fds.timer_irq || c->state.fds.disk_irq;
}

static void fds_sync(NesCart *c, uint64_t cycle)
{
    run_timer(&c->state.fds, cycle);
    run_drive(c, cycle);
    update_irq(c);
}

/* When the drive's next byte with an IRQ comes if nothing changes (NEVER). */
static uint64_t disk_irq_at(const NesCart *c)
{
    const NesFds *f = &c->state.fds;
    uint64_t at = f->drive_at, first;
    uint32_t position = f->position, skip = 0;
    const uint8_t *side;
    if (!(f->control & DRIVE_IRQ) || !f->motor || c->disk.side < 0) {
        return NEVER;
    }
    if ((f->control & DRIVE_RESET) && !f->scanning) {
        return NEVER;
    }
    if (f->end_of_head) {
        at = CORE_MAX(at + 1u, c->disk.in_at);
        first = at + START_DELAY + 1u;
        position = 0;
    } else {
        first = at + f->left;
    }
    if (!(f->control & DRIVE_READ)) {
        return (f->control & DRIVE_CRC) ? NEVER : first;
    }
    if (!(f->control & DRIVE_READY)) {
        return NEVER;
    }
    if (!f->gap_ended || f->end_of_head) {
        side = side_bytes(c);
        while (position + skip < c->disk.side_size && side[position + skip] == 0) {
            skip++;
        }
        skip++;   /* the mark: no IRQ */
    }
    return position + skip < c->disk.side_size ? first + (uint64_t)skip * BYTE_CYCLES : NEVER;
}

static uint64_t fds_irq_at(const NesCart *c)
{
    const NesFds *f = &c->state.fds;
    uint64_t timer = f->timer_on ? f->counted + f->counter + 1u : NEVER;
    return CORE_MIN(timer, disk_irq_at(c));
}

/* ---- The sound ------------------------------------------------------------------ */

#define WAVE_STEPS  64u
#define ENV_SPEED   0xE8u            /* 408Ah at power on */
#define SOUND_LEVEL 159              /* a step of its output (0-63), in the mix's units: at
                                        full volume 2.4 times a pulse's (NESdev) */
#define LOWPASS     15093u           /* its RC filter, about 2 kHz, a 48 kHz frame's step */
#define NO_STEP     UINT64_MAX

/* 4089h's master volume: of 36. */
static const uint8_t MASTER[4] = { 36, 24, 17, 14 };

/* The modulator's steps (4: the counter to 0). */
static const int8_t MOD_STEPS[8] = { 0, 1, 2, 4, 0, -4, -2, -1 };

static NesFdsSound *sound_of(const void *user)
{
    return &((NesCart *)user)->state.fds.sound;
}

static void envelope_restart(NesFdsEnvelope *e, uint8_t speed)
{
    e->timer = 8u * (e->speed + 1u) * speed;
}

/* 4080h or 4084h: its speed or gain, its direction, off. */
static void envelope_write(NesFdsEnvelope *e, uint8_t value, uint8_t speed)
{
    e->speed = value & 0x3Fu;
    e->increase = (value & 0x40u) != 0;
    e->off = (value & 0x80u) != 0;
    envelope_restart(e, speed);
    if (e->off) {
        e->gain = e->speed;
    }
}

/* A cycle of an envelope: whether its gain stepped. */
static bool envelope_tick(NesFdsEnvelope *e, uint8_t speed)
{
    if (--e->timer != 0) {
        return false;
    }
    envelope_restart(e, speed);
    if (e->increase && e->gain < 32u) {
        e->gain++;
    } else if (!e->increase && e->gain > 0) {
        e->gain--;
    }
    return true;
}

static uint64_t timer_cycles(uint32_t timer)
{
    return timer != 0 ? timer : (uint64_t)1 << 32;
}

/* A 7-bit signed counter's value. */
static int8_t wrap7(int value)
{
    value &= 0x7F;
    return (int8_t)(value >= 64 ? value - 128 : value);
}

/* The pitch's change from the counter, the modulator's gain and the wave's frequency
 * (NESdev's steps: the strange rounding, the wrap, the rounding to nearest). */
static void update_mod(NesFdsSound *s)
{
    int32_t temp = s->counter * (int32_t)s->mod.gain, rest = temp & 0x0F;
    temp >>= 4;
    if (rest > 0 && (temp & 0x80) == 0) {
        temp += s->counter < 0 ? -1 : 2;
    }
    if (temp >= 192) {
        temp -= 256;
    } else if (temp < -64) {
        temp += 256;
    }
    temp *= (int32_t)s->freq;
    rest = temp & 0x3F;
    temp >>= 6;
    s->mod_out = temp + (rest >= 32 ? 1 : 0);
}

static bool envelopes_run(const NesFdsSound *s)
{
    return !s->halt && !s->env_halt && s->env_speed > 0;
}

static bool modulator_runs(const NesFdsSound *s)
{
    return !s->mod_off && s->mod_freq > 0;
}

/* The wave's step: its frequency moved by the modulator, 0 when it does not step. */
static uint32_t pitch_of(const NesFdsSound *s)
{
    int32_t pitch = (int32_t)s->freq + s->mod_out;
    return !s->halt && !s->wave_write && pitch > 0 ? (uint32_t)pitch : 0u;
}

/* The cycles an accumulator adding `step` takes to overflow (16 bits) from `acc`. */
static uint64_t overflow_in(uint16_t acc, uint32_t step)
{
    return step != 0 ? (0x10000u - acc + step - 1u) / step : NO_STEP;
}

/* The cycles before the one where something steps (NO_STEP: none will). */
static uint64_t sound_quiet(const NesFdsSound *s)
{
    uint64_t at = NO_STEP;
    if (envelopes_run(s)) {
        if (!s->volume.off) {
            at = timer_cycles(s->volume.timer);
        }
        if (!s->mod.off) {
            at = CORE_MIN(at, timer_cycles(s->mod.timer));
        }
    }
    if (modulator_runs(s)) {
        at = CORE_MIN(at, overflow_in(s->mod_acc, s->mod_freq));
    }
    at = CORE_MIN(at, overflow_in(s->acc, pitch_of(s)));
    return at == NO_STEP ? NO_STEP : at - 1u;
}

/* `cycles` cycles in which nothing steps. */
static void sound_advance(NesFdsSound *s, uint64_t cycles)
{
    if (envelopes_run(s)) {
        if (!s->volume.off) {
            s->volume.timer -= (uint32_t)cycles;
        }
        if (!s->mod.off) {
            s->mod.timer -= (uint32_t)cycles;
        }
    }
    if (modulator_runs(s)) {
        s->mod_acc = (uint16_t)(s->mod_acc + cycles * s->mod_freq);
    }
    s->acc = (uint16_t)(s->acc + cycles * pitch_of(s));
}

/* A cycle where something steps, in Mesen's order: the envelopes, the modulator, the wave. */
static void sound_cycle(NesFdsSound *s)
{
    uint32_t pitch;
    if (envelopes_run(s)) {
        if (!s->volume.off) {
            envelope_tick(&s->volume, s->env_speed);
        }
        if (!s->mod.off && envelope_tick(&s->mod, s->env_speed)) {
            update_mod(s);
        }
    }
    if (modulator_runs(s)) {
        s->mod_acc = (uint16_t)(s->mod_acc + s->mod_freq);
        if (s->mod_acc < s->mod_freq) {
            uint8_t step = s->table[s->mod_position];
            s->counter = step == 4u ? 0 : wrap7(s->counter + MOD_STEPS[step]);
            s->mod_position = (uint8_t)((s->mod_position + 1u) & (WAVE_STEPS - 1u));
            update_mod(s);
        }
    }
    pitch = pitch_of(s);
    if (pitch != 0) {
        s->acc = (uint16_t)(s->acc + pitch);
        if (s->acc < pitch) {
            s->position = (uint8_t)((s->position + 1u) & (WAVE_STEPS - 1u));
        }
    }
}

/* Its output, 0-63. */
static int32_t sound_out(const NesFdsSound *s)
{
    unsigned gain = CORE_MIN(s->volume.gain, 32u);
    return (int32_t)(s->wave[s->position] * gain * MASTER[s->master] / 1152u);
}

static uint64_t sound_next(const void *user)
{
    uint64_t quiet = sound_quiet(sound_of(user));
    return quiet == NO_STEP ? NES_APU_NEVER : quiet;
}

static void sound_steps(void *user, NesApuPass *pass, uint64_t start, uint64_t stop)
{
    NesFdsSound *s = sound_of(user);
    uint64_t at = start;
    int32_t out = sound_out(s);
    while (at < stop) {
        uint64_t quiet = sound_quiet(s);
        int32_t now;
        if (quiet >= stop - at) {
            sound_advance(s, stop - at);
            break;
        }
        sound_advance(s, quiet);
        at += quiet;
        sound_cycle(s);
        now = sound_out(s);
        if (now != out && pass != NULL) {
            nes_apu_record(pass, (uint32_t)(at - start), (now - out) * SOUND_LEVEL);
        }
        out = now;
        at++;
    }
}

static int32_t sound_level(const void *user)
{
    return sound_out(sound_of(user)) * SOUND_LEVEL;
}

static const NesApuSound FDS_SOUND = { sound_next, sound_steps, sound_level, LOWPASS };

/* 4040h-408Ah written. */
static void sound_write(NesFdsSound *s, uint16_t address, uint8_t value)
{
    if (address < 0x4080u) {
        if (s->wave_write) {
            s->wave[address & (WAVE_STEPS - 1u)] = value & 0x3Fu;
        }
        return;
    }
    switch (address) {
    case 0x4080:
        envelope_write(&s->volume, value, s->env_speed);
        break;
    case 0x4082:
        s->freq = (uint16_t)((s->freq & 0x0F00u) | value);
        break;
    case 0x4083:
        s->freq = (uint16_t)((s->freq & 0x00FFu) | (value & 0x0Fu) << 8);
        s->halt = (value & 0x80u) != 0;
        s->env_halt = (value & 0x40u) != 0;
        if (s->halt) {
            s->position = 0;
        }
        if (s->env_halt) {
            envelope_restart(&s->volume, s->env_speed);
            envelope_restart(&s->mod, s->env_speed);
        }
        break;
    case 0x4084:
        envelope_write(&s->mod, value, s->env_speed);
        break;
    case 0x4085:
        s->counter = wrap7(value);
        break;
    case 0x4086:
        s->mod_freq = (uint16_t)((s->mod_freq & 0x0F00u) | value);
        break;
    case 0x4087:
        s->mod_freq = (uint16_t)((s->mod_freq & 0x00FFu) | (value & 0x0Fu) << 8);
        s->mod_off = (value & 0x80u) != 0;
        if (s->mod_off) {
            s->mod_acc = 0;
        }
        break;
    case 0x4088:
        if (s->mod_off) {
            s->table[s->mod_position] = value & 7u;
            s->table[(s->mod_position + 1u) & (WAVE_STEPS - 1u)] = value & 7u;
            s->mod_position = (uint8_t)((s->mod_position + 2u) & (WAVE_STEPS - 1u));
        }
        break;
    case 0x4089:
        s->master = value & 3u;
        s->wave_write = (value & 0x80u) != 0;
        break;
    case 0x408A:
        s->env_speed = value;
        break;
    default:
        break;
    }
}

/* 4040h-407Fh (the wave: the step played unless it is being written), 4090h and 4092h (the
 * gains); the open bus's bits 6-7 above them. */
static uint8_t sound_read(const NesFdsSound *s, uint16_t address, uint8_t bus)
{
    uint8_t value;
    if (address < 0x4080u) {
        value = s->wave[s->wave_write ? address & (WAVE_STEPS - 1u) : s->position];
    } else if (address == 0x4090u || address == 0x4092u) {
        value = address == 0x4090u ? s->volume.gain : s->mod.gain;
    } else {
        return bus;
    }
    return (uint8_t)((bus & 0xC0u) | (value & 0x3Fu));
}

/* ---- The registers -------------------------------------------------------------- */

static unsigned fds_write(NesCart *c, uint64_t cycle, uint16_t address, uint8_t value)
{
    NesFds *f = &c->state.fds;
    unsigned changed = NES_CART_IRQ;
    if (address >= 0x4024u && address <= 0x4026u && !f->disk_regs) {
        return 0;
    }
    if (address >= 0x4040u) {
        if (f->sound_regs && address <= 0x408Au) {
            sound_write(&f->sound, address, value);
        }
        return 0;
    }
    switch (address) {
    case 0x4020:
        f->reload = (uint16_t)((f->reload & 0xFF00u) | value);
        return 0;
    case 0x4021:
        f->reload = (uint16_t)((f->reload & 0x00FFu) | value << 8);
        return 0;
    case 0x4022:
        f->repeat = (value & 1u) != 0;
        f->timer_on = (value & 2u) && f->disk_regs;
        if (f->timer_on) {
            f->counter = f->reload;
            f->counted = cycle;
        } else {
            f->timer_irq = false;
        }
        break;
    case 0x4023:
        f->disk_regs = (value & 1u) != 0;
        f->sound_regs = (value & 2u) != 0;
        if (!f->disk_regs) {
            f->timer_on = false;
            f->timer_irq = false;
            f->disk_irq = false;
        }
        break;
    case 0x4024:
        f->write_data = value;
        f->transferred = false;
        f->disk_irq = false;
        break;
    case 0x4025:
        f->control = value;
        f->motor = (value & DRIVE_MOTOR) != 0;
        f->disk_irq = false;
        c->mirroring = (value & DRIVE_MIRROR) ? NES_MIRROR_HORIZONTAL : NES_MIRROR_VERTICAL;
        changed |= NES_CART_BANKS;
        break;
    case 0x4026:
        f->external = value;
        return 0;
    default:
        return 0;
    }
    update_irq(c);
    return changed;
}

static uint8_t fds_read(NesCart *c, uint64_t cycle, uint16_t address, uint8_t bus,
                        unsigned *changed)
{
    NesFds *f = &c->state.fds;
    uint8_t value = bus;
    bool in = disk_in(c, cycle);
    if (address >= 0x4040u) {
        return f->sound_regs ? sound_read(&f->sound, address, bus) : bus;
    }
    if (!f->disk_regs) {
        return bus;
    }
    switch (address) {
    case 0x4030:
        value = (uint8_t)((bus & 0x2Cu) | (f->timer_irq ? 0x01u : 0u) |
                          (f->transferred ? 0x02u : 0u) | (f->end_of_head ? 0x40u : 0u));
        f->transferred = false;
        f->timer_irq = false;
        f->disk_irq = false;
        *changed = NES_CART_IRQ;
        break;
    case 0x4031:
        value = f->read_data;
        f->transferred = false;
        f->disk_irq = false;
        *changed = NES_CART_IRQ;
        break;
    case 0x4032:
        value = (uint8_t)((bus & 0xF8u) | (in ? 0u : 0x05u) | (in && f->scanning ? 0u : 0x02u));
        break;
    case 0x4033:
        value = (uint8_t)(0x80u | (f->external & 0x7Fu));   /* the battery good */
        break;
    default:
        break;
    }
    update_irq(c);
    return value;
}

/* The RAM at 6000h-DFFFh, the BIOS at E000h, the CHR RAM, the registers on. */
static void fds_reset(NesCart *c)
{
    NesFds *f = &c->state.fds;
    unsigned i;
    for (i = 0; i < 3u; i++) {
        c->prg_bank[i] = (i + 1u) * NES_PRG_BANK;
    }
    c->prg_bank[3] = 0;
    c->prg_ram = 0x07;
    for (i = 0; i < 8u; i++) {
        c->chr_bank[i] = i * NES_CHR_BANK;
    }
    c->mirroring = NES_MIRROR_VERTICAL;
    c->low_bank = 0;
    c->ram_on = true;
    c->ram_writable = true;
    c->irq = false;
    f->disk_regs = true;
    f->sound_regs = true;
    f->end_of_head = true;
    f->sound.env_speed = ENV_SPEED;
}

const NesMapper nes_mapper_fds = {
    20, "FDS", 1u, 0, 0, fds_reset, fds_write, fds_read, fds_sync, fds_irq_at, NULL, NULL,
    &FDS_SOUND,
};

/* ---- Disks ---------------------------------------------------------------------- */

/* A disk's sides: after fwNES's header, or the whole file. */
static const uint8_t *sides_of(const uint8_t *bytes, size_t size, unsigned *count)
{
    if (size >= HEADER_SIZE && memcmp(bytes, "FDS\x1A", 4) == 0) {
        *count = bytes[4];
        return bytes + HEADER_SIZE;
    }
    *count = (unsigned)(size / NES_FDS_SIDE);
    return bytes;
}

bool nes_fds_is_disk(const uint8_t *bytes, size_t size)
{
    return (size >= HEADER_SIZE && memcmp(bytes, "FDS\x1A", 4) == 0) ||
           (size >= sizeof FIRST_BLOCK - 1u &&
            memcmp(bytes, FIRST_BLOCK, sizeof FIRST_BLOCK - 1u) == 0);
}

CoreStatus nes_fds_open(NesCart *c, const uint8_t *bios, size_t bios_size,
                        const uint8_t *disk, size_t size, CoreError *err)
{
    unsigned count, i;
    const uint8_t *sides = sides_of(disk, size, &count);
    uint32_t side_size = NES_FDS_SIDE;
    memset(c, 0, sizeof *c);
    if (bios_size != NES_FDS_BIOS_SIZE) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "the BIOS has %zu bytes, not 8 KB",
                              bios_size);
    }
    if (count == 0 || (size_t)(sides - disk) + (size_t)count * NES_FDS_SIDE > size) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                              "not a disk (sides of %u bytes)", NES_FDS_SIDE);
    }
    for (i = 0; i < count; i++) {
        const uint8_t *side = sides + i * NES_FDS_SIDE;
        if (memcmp(side, FIRST_BLOCK, sizeof FIRST_BLOCK - 1u) != 0) {
            return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                                  "side %u does not start with the disk's header", i + 1u);
        }
        side_size = CORE_MAX(side_size, lay_side(side, NULL));
    }
    c->disk.side_size = side_size;
    c->disk.sides = (uint8_t)count;
    c->disk.raw = (uint8_t *)core_alloc_zero((size_t)count * side_size);
    for (i = 0; i < count; i++) {
        lay_side(sides + i * NES_FDS_SIDE, c->disk.raw + i * side_size);
    }
    c->prg = (uint8_t *)core_alloc(NES_FDS_BIOS_SIZE);
    memcpy(c->prg, bios, NES_FDS_BIOS_SIZE);
    c->prg_size = NES_FDS_BIOS_SIZE;
    c->prg_mask = NES_FDS_BIOS_SIZE - 1u;
    c->chr = (uint8_t *)core_alloc_zero(CHR_SIZE);
    c->chr_size = CHR_SIZE;
    c->chr_mask = CHR_SIZE - 1u;
    c->chr_ram = true;
    c->ram = (uint8_t *)core_alloc_zero(RAM_SIZE);
    c->ram_size = RAM_SIZE;
    c->ram_mask = RAM_SIZE - 1u;
    c->wired = NES_MIRROR_VERTICAL;
    c->number = nes_mapper_fds.number;
    c->mapper = &nes_mapper_fds;
    nes_cart_reset(c);
    return CORE_STATUS_OK;
}

void nes_fds_insert(NesCart *c, int side, uint64_t cycle)
{
    NesDisk *d = &c->disk;
    fds_sync(c, cycle);
    if (side >= (int)d->sides) {
        return;
    }
    if (d->side >= 0 && cycle >= d->in_at) {
        d->out_at = cycle;   /* it goes out now */
    }
    d->side = (int8_t)side;
    d->in_at = side < 0 ? NEVER : CORE_MAX(cycle, d->out_at + NES_FDS_SWAP);
}

uint8_t *nes_fds_image(const NesCart *c, size_t *size)
{
    const NesDisk *d = &c->disk;
    uint8_t *out = (uint8_t *)core_alloc_zero((size_t)d->sides * NES_FDS_SIDE);
    unsigned i;
    for (i = 0; i < d->sides; i++) {
        read_side(d->raw + i * d->side_size, d->side_size, out + i * NES_FDS_SIDE);
    }
    *size = (size_t)d->sides * NES_FDS_SIDE;
    return out;
}
