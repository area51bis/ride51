/*
 * emu/gsu/gsu.c - The Super FX (see gsu.h).
 *
 * The instructions, their flags and their times as ares's GSU and SuperFX.
 */
#include "emu/gsu/gsu.h"

#include <stddef.h>
#include <string.h>

#define R14 (1u << 14)
#define R15 (1u << 15)
#define PREFIXES (GSU_SFR_B | GSU_SFR_ALT1 | GSU_SFR_ALT2)
#define NOP_OPCODE 0x01u

/* ---- Time and memory ---------------------------------------------------------------- */

static unsigned byte_clocks(const Gsu *g)
{
    return g->clsr ? 5u : 6u;
}

static void step(Gsu *g, unsigned clocks)
{
    g->t += clocks;
}

/* The board's bus as the GSU sees it: ROM at 00h-3Fh (LoROM's halves) and 40h-5Fh, RAM at
 * 70h-71h; refused while the CPU has them (SCMR's RON, RAN clear). */
static uint8_t bus_read(Gsu *g, uint32_t address)
{
    uint32_t offset;
    if ((address & 0xC00000u) == 0) {
        offset = (((address & 0x3F0000u) >> 1) | (address & 0x7FFFu)) & g->rom_mask;
    } else if ((address & 0xE00000u) == 0x400000u) {
        offset = address & g->rom_mask;
    } else if ((address & 0xFE0000u) == 0x700000u) {
        g->refused |= !g->ran;
        return g->ram[address & g->ram_mask];
    } else {
        return 0;
    }
    g->refused |= !g->ron;
    return offset < g->rom_size ? g->rom[offset] : 0;
}

static void ram_write(Gsu *g, uint32_t address, uint8_t value)
{
    if ((address & 0xFE0000u) == 0x700000u) {
        if (!g->ran) {
            g->refused = true;
            return;
        }
        g->ram[address & g->ram_mask] = value;
    }
}

/* The ROM buffer: R14's byte of bank ROMBR, ready a byte's time after R14 changed. */
static void sync_rom(Gsu *g)
{
    if (g->t < g->rom_ready) {
        g->t = g->rom_ready;
    }
}

static void update_rom(Gsu *g)
{
    g->rom_ready = g->t + byte_clocks(g);
    g->romdr = bus_read(g, (uint32_t)g->rombr << 16 | g->r[14]);
}

static uint8_t read_rom_buffer(Gsu *g)
{
    sync_rom(g);
    return g->romdr;
}

/* The RAM buffer: a write lands a byte's time later; the next access waits for it. */
static void sync_ram(Gsu *g)
{
    if (g->t < g->ram_ready) {
        g->t = g->ram_ready;
    }
}

static uint8_t read_ram(Gsu *g, uint16_t address)
{
    sync_ram(g);
    return bus_read(g, 0x700000u + ((uint32_t)g->rambr << 16) + address);
}

static void write_ram(Gsu *g, uint16_t address, uint8_t value)
{
    sync_ram(g);
    g->ram_ready = g->t + byte_clocks(g);
    ram_write(g, 0x700000u + ((uint32_t)g->rambr << 16) + address, value);
}

/* ---- The instruction cache and the prefetch ------------------------------------------- */

static void flush_cache(Gsu *g)
{
    g->cache_valid = 0;
}

/* A byte of code: from the cache (its line filled first), or the ROM or RAM. */
static uint8_t read_opcode_slow(Gsu *g, uint16_t address)
{
    unsigned offset = (uint16_t)(address - g->cbr);
    if (offset < 512u) {
        if (!(g->cache_valid & (1u << (offset >> 4)))) {
            unsigned dp = offset & 0xFFF0u, n;
            uint32_t sp = ((uint32_t)g->pbr << 16) + ((g->cbr + dp) & 0xFFF0u);
            for (n = 0; n < 16u; n++) {
                step(g, byte_clocks(g));
                g->cache[dp++] = bus_read(g, sp++);
            }
            if (!g->refused) {
                g->cache_valid |= 1u << (offset >> 4);
            }
        } else {
            step(g, g->clsr ? 1u : 2u);
        }
        return g->cache[offset];
    }
    if (g->pbr <= 0x5Fu) {
        sync_rom(g);
    } else {
        sync_ram(g);
    }
    step(g, byte_clocks(g));
    return bus_read(g, (uint32_t)g->pbr << 16 | address);
}

CORE_FORCE_INLINE uint8_t read_opcode(Gsu *g, uint16_t address)
{
    unsigned offset = (uint16_t)(address - g->cbr);
    if (CORE_LIKELY(offset < 512u && (g->cache_valid >> (offset >> 4) & 1u))) {
        g->t += g->clsr ? 1u : 2u;
        return g->cache[offset];
    }
    return read_opcode_slow(g, address);
}

/* The prefetched byte, the next one fetched (an operand's). */
static uint8_t pipe(Gsu *g)
{
    uint8_t result = g->pipeline;
    g->r[15]++;
    g->pipeline = read_opcode(g, g->r[15]);
    return result;
}

/* ---- Registers and flags -------------------------------------------------------------- */

static void set(Gsu *g, unsigned n, unsigned value)
{
    g->r[n] = (uint16_t)value;
    g->modified |= 1u << n;
}

#define SR(g) ((unsigned)(g)->r[(g)->sreg])
#define ALT1(g) (((g)->sfr & GSU_SFR_ALT1) != 0)
#define ALT2(g) (((g)->sfr & GSU_SFR_ALT2) != 0)
#define CY(g) (((g)->sfr >> 2) & 1u)

static void set_dr(Gsu *g, unsigned value)
{
    set(g, g->dreg, value);
}

static void flag(Gsu *g, unsigned bit, bool on)
{
    g->sfr = (uint16_t)(on ? g->sfr | bit : g->sfr & ~bit);
}

/* S and Z from a 16-bit result. */
static void sz(Gsu *g, unsigned value)
{
    value &= 0xFFFFu;
    g->sfr = (uint16_t)((g->sfr & ~(GSU_SFR_S | GSU_SFR_Z)) | ((value & 0x8000u) ? GSU_SFR_S : 0) |
                        (value == 0 ? GSU_SFR_Z : 0));
}

/* The prefixes' end: an instruction done. */
static void done(Gsu *g)
{
    g->sfr &= (uint16_t)~PREFIXES;
    g->sreg = g->dreg = 0;
}

/* ---- PLOT and RPIX ------------------------------------------------------------------- */

static uint8_t color(const Gsu *g, uint8_t source)
{
    if (g->por_high_nibble) {
        return (uint8_t)((g->colr & 0xF0u) | (source >> 4));
    }
    if (g->por_freeze_high) {
        return (uint8_t)((g->colr & 0xF0u) | (source & 0x0Fu));
    }
    return source;
}

static unsigned bits_per_pixel(const Gsu *g)
{
    return 2u << (g->md - (g->md >> 1));   /* 2, 4, 4, 8 */
}

/* The address of row y & 7 of the character holding (x, y): its first bitplanes' word. */
static uint32_t char_row(const Gsu *g, unsigned x, unsigned y)
{
    unsigned cn;
    switch (g->por_obj ? 3u : g->ht) {
    case 0: cn = ((x & 0xF8u) << 1) + ((y & 0xF8u) >> 3); break;
    case 1: cn = ((x & 0xF8u) << 1) + ((x & 0xF8u) >> 1) + ((y & 0xF8u) >> 3); break;
    case 2: cn = ((x & 0xF8u) << 1) + (x & 0xF8u) + ((y & 0xF8u) >> 3); break;
    default:
        cn = ((y & 0x80u) << 2) + ((x & 0x80u) << 1) + ((y & 0x78u) << 1) + ((x & 0x78u) >> 3);
        break;
    }
    return 0x700000u + cn * (bits_per_pixel(g) << 3) + ((uint32_t)g->scbr << 10) +
           (y & 7u) * 2u;
}

/* Bitplane n's byte within a character row: 0, 1, 16, 17, 32, 33, 48, 49. */
#define PLANE(n) ((((n) >> 1) << 4) + ((n) & 1u))

static void flush_pixels(Gsu *g, GsuPixelCache *cache)
{
    unsigned x, y, n, bpp;
    uint32_t address;
    if (cache->pending == 0) {
        return;
    }
    x = (uint8_t)(cache->offset << 3);
    y = (uint8_t)(cache->offset >> 5);
    address = char_row(g, x, y);
    bpp = bits_per_pixel(g);
    for (n = 0; n < bpp; n++) {
        uint32_t at = address + PLANE(n);
        uint8_t data = 0;
        unsigned i;
        for (i = 0; i < 8u; i++) {
            data = (uint8_t)(data | ((cache->data[i] >> n) & 1u) << i);
        }
        if (cache->pending != 0xFFu) {
            step(g, byte_clocks(g));
            data = (uint8_t)((data & cache->pending) | (bus_read(g, at) & ~cache->pending));
        }
        step(g, byte_clocks(g));
        ram_write(g, at, data);
    }
    cache->pending = 0;
}

static void plot(Gsu *g, uint8_t x, uint8_t y)
{
    uint8_t c = g->colr;
    uint16_t offset;
    if (!g->por_transparent) {
        unsigned visible = g->md == 3u && !g->por_freeze_high ? c : (c & 0x0Fu);
        if (visible == 0) {
            return;
        }
    }
    if (g->por_dither && g->md != 3u) {
        if ((x ^ y) & 1u) {
            c >>= 4;
        }
        c &= 0x0Fu;
    }
    offset = (uint16_t)((y << 5) + (x >> 3));
    if (offset != g->pixel[0].offset) {
        flush_pixels(g, &g->pixel[1]);
        g->pixel[1] = g->pixel[0];
        g->pixel[0].pending = 0;
        g->pixel[0].offset = offset;
    }
    x = (uint8_t)((x & 7u) ^ 7u);
    g->pixel[0].data[x] = c;
    g->pixel[0].pending |= (uint8_t)(1u << x);
    if (g->pixel[0].pending == 0xFFu) {
        flush_pixels(g, &g->pixel[1]);
        g->pixel[1] = g->pixel[0];
        g->pixel[0].pending = 0;
    }
}

static uint8_t rpix(Gsu *g, uint8_t x, uint8_t y)
{
    uint32_t address;
    unsigned n, bpp = bits_per_pixel(g);
    uint8_t data = 0;
    flush_pixels(g, &g->pixel[1]);
    flush_pixels(g, &g->pixel[0]);
    address = char_row(g, x, y);
    x = (uint8_t)((x & 7u) ^ 7u);
    for (n = 0; n < bpp; n++) {
        step(g, byte_clocks(g));
        data = (uint8_t)(data | ((bus_read(g, address + PLANE(n)) >> x) & 1u) << n);
    }
    return data;
}

/* ---- The instructions ----------------------------------------------------------------- */

typedef void (*Instruction)(Gsu *g, unsigned op);

static void op_stop(Gsu *g, unsigned op)
{
    CORE_UNUSED(op);
    if (!g->cfgr_irq) {
        g->sfr |= GSU_SFR_IRQ;
        g->irq_raised = true;
        g->irq_at = g->t;
    }
    g->sfr &= (uint16_t)~GSU_SFR_G;
    g->pipeline = NOP_OPCODE;
    done(g);
}

static void op_nop(Gsu *g, unsigned op)
{
    CORE_UNUSED(op);
    done(g);
}

static void op_cache(Gsu *g, unsigned op)
{
    CORE_UNUSED(op);
    if (g->cbr != (g->r[15] & 0xFFF0u)) {
        g->cbr = g->r[15] & 0xFFF0u;
        flush_cache(g);
    }
    done(g);
}

static void op_lsr(Gsu *g, unsigned op)
{
    unsigned v = SR(g);
    CORE_UNUSED(op);
    flag(g, GSU_SFR_CY, v & 1u);
    set_dr(g, v >> 1);
    sz(g, v >> 1);
    done(g);
}

static void op_rol(Gsu *g, unsigned op)
{
    unsigned v = SR(g), r = ((v << 1) | CY(g)) & 0xFFFFu;
    CORE_UNUSED(op);
    set_dr(g, r);
    sz(g, r);
    flag(g, GSU_SFR_CY, (v & 0x8000u) != 0);
    done(g);
}

/* BRA, BLT, BGE, BNE, BEQ, BPL, BMI, BCC, BCS, BVC, BVS: the prefixes kept. */
static void op_branch(Gsu *g, unsigned op)
{
    unsigned s = (g->sfr >> 3) & 1u, ov = (g->sfr >> 4) & 1u, z = (g->sfr >> 1) & 1u;
    unsigned cy = CY(g);
    int8_t displacement = (int8_t)pipe(g);
    bool take;
    switch (op) {
    case 0x05: take = true; break;
    case 0x06: take = (s ^ ov) == 0; break;
    case 0x07: take = (s ^ ov) == 1; break;
    case 0x08: take = z == 0; break;
    case 0x09: take = z == 1; break;
    case 0x0A: take = s == 0; break;
    case 0x0B: take = s == 1; break;
    case 0x0C: take = cy == 0; break;
    case 0x0D: take = cy == 1; break;
    case 0x0E: take = ov == 0; break;
    default: take = ov == 1; break;
    }
    if (take) {
        set(g, 15, g->r[15] + (unsigned)(int)displacement);
    }
}

static void op_to(Gsu *g, unsigned op)
{
    if (!(g->sfr & GSU_SFR_B)) {
        g->dreg = op & 15u;
        return;
    }
    set(g, op & 15u, SR(g));   /* MOVE */
    done(g);
}

static void op_with(Gsu *g, unsigned op)
{
    g->sreg = g->dreg = op & 15u;
    g->sfr |= GSU_SFR_B;
}

static void op_store(Gsu *g, unsigned op)
{
    unsigned v = SR(g);
    g->ramaddr = g->r[op & 15u];
    write_ram(g, g->ramaddr, (uint8_t)v);
    if (!ALT1(g)) {
        write_ram(g, g->ramaddr ^ 1u, (uint8_t)(v >> 8));
    }
    done(g);
}

static void op_loop(Gsu *g, unsigned op)
{
    CORE_UNUSED(op);
    set(g, 12, g->r[12] - 1u);
    sz(g, g->r[12]);
    if (g->r[12] != 0) {
        set(g, 15, g->r[13]);
    }
    done(g);
}

static void op_alt(Gsu *g, unsigned op)
{
    static const uint16_t ALTS[3] = { GSU_SFR_ALT1, GSU_SFR_ALT2, GSU_SFR_ALT1 | GSU_SFR_ALT2 };
    g->sfr &= (uint16_t)~GSU_SFR_B;
    g->sfr |= ALTS[op - 0x3Du];
}

static void op_load(Gsu *g, unsigned op)
{
    unsigned v;
    g->ramaddr = g->r[op & 15u];
    v = read_ram(g, g->ramaddr);
    if (!ALT1(g)) {
        v |= (unsigned)read_ram(g, g->ramaddr ^ 1u) << 8;
    }
    set_dr(g, v);
    done(g);
}

static void op_plot(Gsu *g, unsigned op)
{
    CORE_UNUSED(op);
    if (!ALT1(g)) {
        plot(g, (uint8_t)g->r[1], (uint8_t)g->r[2]);
        set(g, 1, g->r[1] + 1u);
    } else {   /* RPIX */
        unsigned v = rpix(g, (uint8_t)g->r[1], (uint8_t)g->r[2]);
        set_dr(g, v);
        sz(g, v);
    }
    done(g);
}

static void op_swap(Gsu *g, unsigned op)
{
    unsigned v = SR(g), r = ((v >> 8) | (v << 8)) & 0xFFFFu;
    CORE_UNUSED(op);
    set_dr(g, r);
    sz(g, r);
    done(g);
}

static void set_por(Gsu *g, unsigned v)
{
    g->por_obj = (v & 0x10u) != 0;
    g->por_freeze_high = (v & 0x08u) != 0;
    g->por_high_nibble = (v & 0x04u) != 0;
    g->por_dither = (v & 0x02u) != 0;
    g->por_transparent = (v & 0x01u) != 0;
}

static void op_color(Gsu *g, unsigned op)
{
    CORE_UNUSED(op);
    if (!ALT1(g)) {
        g->colr = color(g, (uint8_t)SR(g));
    } else {   /* CMODE */
        set_por(g, SR(g));
    }
    done(g);
}

static void op_not(Gsu *g, unsigned op)
{
    unsigned r = ~SR(g) & 0xFFFFu;
    CORE_UNUSED(op);
    set_dr(g, r);
    sz(g, r);
    done(g);
}

/* ADD, ADC; with ALT2 the operand the opcode's number. */
static void op_add(Gsu *g, unsigned op)
{
    unsigned n = ALT2(g) ? op & 15u : g->r[op & 15u], s = SR(g);
    unsigned r = s + n + (ALT1(g) ? CY(g) : 0u);
    flag(g, GSU_SFR_OV, (~(s ^ n) & (n ^ r) & 0x8000u) != 0);
    flag(g, GSU_SFR_CY, r >= 0x10000u);
    sz(g, r);
    set_dr(g, r);
    done(g);
}

/* SUB, SBC, SUB #, CMP (ALT3: nothing written). */
static void op_sub(Gsu *g, unsigned op)
{
    bool alt1 = ALT1(g), alt2 = ALT2(g);
    unsigned n = (!alt2 || alt1) ? g->r[op & 15u] : op & 15u, s = SR(g);
    int32_t r = (int32_t)s - (int32_t)n - (int32_t)((!alt2 && alt1) ? CY(g) ^ 1u : 0u);
    flag(g, GSU_SFR_OV, ((s ^ n) & (s ^ (unsigned)r) & 0x8000u) != 0);
    flag(g, GSU_SFR_CY, r >= 0);
    sz(g, (unsigned)r);
    if (!alt2 || !alt1) {
        set_dr(g, (unsigned)r);
    }
    done(g);
}

static void op_merge(Gsu *g, unsigned op)
{
    unsigned r = (g->r[7] & 0xFF00u) | (g->r[8] >> 8);
    CORE_UNUSED(op);
    set_dr(g, r);
    flag(g, GSU_SFR_OV, (r & 0xC0C0u) != 0);
    flag(g, GSU_SFR_S, (r & 0x8080u) != 0);
    flag(g, GSU_SFR_CY, (r & 0xE0E0u) != 0);
    flag(g, GSU_SFR_Z, (r & 0xF0F0u) != 0);
    done(g);
}

/* AND, BIC; # with ALT2. */
static void op_and(Gsu *g, unsigned op)
{
    unsigned n = ALT2(g) ? op & 15u : g->r[op & 15u];
    unsigned r = SR(g) & (ALT1(g) ? ~n : n) & 0xFFFFu;
    set_dr(g, r);
    sz(g, r);
    done(g);
}

/* MULT, UMULT (8 x 8); # with ALT2; the slow multiplier's extra clocks. */
static void op_mult(Gsu *g, unsigned op)
{
    unsigned n = ALT2(g) ? op & 15u : g->r[op & 15u], s = SR(g), r;
    r = !ALT1(g) ? (unsigned)((int8_t)s * (int8_t)n) & 0xFFFFu : ((s & 0xFFu) * (n & 0xFFu));
    set_dr(g, r);
    sz(g, r);
    done(g);
    if (!g->cfgr_ms0) {
        step(g, g->clsr ? 1u : 2u);
    }
}

static void op_sbk(Gsu *g, unsigned op)
{
    unsigned v = SR(g);
    CORE_UNUSED(op);
    write_ram(g, g->ramaddr, (uint8_t)v);
    write_ram(g, g->ramaddr ^ 1u, (uint8_t)(v >> 8));
    done(g);
}

static void op_link(Gsu *g, unsigned op)
{
    set(g, 11, g->r[15] + (op & 15u));
    done(g);
}

static void op_sex(Gsu *g, unsigned op)
{
    unsigned r = (unsigned)(int)(int8_t)SR(g) & 0xFFFFu;
    CORE_UNUSED(op);
    set_dr(g, r);
    sz(g, r);
    done(g);
}

/* ASR, DIV2 (FFFFh to 0). */
static void op_asr(Gsu *g, unsigned op)
{
    unsigned s = SR(g), r = ((unsigned)((int16_t)s >> 1) + (ALT1(g) ? (s + 1u) >> 16 : 0u));
    CORE_UNUSED(op);
    r &= 0xFFFFu;
    flag(g, GSU_SFR_CY, s & 1u);
    set_dr(g, r);
    sz(g, r);
    done(g);
}

static void op_ror(Gsu *g, unsigned op)
{
    unsigned s = SR(g), r = (CY(g) << 15) | (s >> 1);
    CORE_UNUSED(op);
    set_dr(g, r);
    sz(g, r);
    flag(g, GSU_SFR_CY, s & 1u);
    done(g);
}

/* JMP, LJMP (the bank from the register, the address from FROM's). */
static void op_jmp(Gsu *g, unsigned op)
{
    if (!ALT1(g)) {
        set(g, 15, g->r[op & 15u]);
    } else {
        g->pbr = (uint8_t)(g->r[op & 15u] & 0x7Fu);
        set(g, 15, SR(g));
        g->cbr = g->r[15] & 0xFFF0u;
        flush_cache(g);
    }
    done(g);
}

static void op_lob(Gsu *g, unsigned op)
{
    unsigned r = SR(g) & 0xFFu;
    CORE_UNUSED(op);
    set_dr(g, r);
    flag(g, GSU_SFR_S, (r & 0x80u) != 0);
    flag(g, GSU_SFR_Z, r == 0);
    done(g);
}

/* FMULT, LMULT (16 x 16 with R6; LMULT's low half to R4). */
static void op_fmult(Gsu *g, unsigned op)
{
    uint32_t result = (uint32_t)((int32_t)(int16_t)SR(g) * (int16_t)g->r[6]);
    CORE_UNUSED(op);
    if (ALT1(g)) {
        set(g, 4, result & 0xFFFFu);
    }
    set_dr(g, result >> 16);
    sz(g, result >> 16);
    flag(g, GSU_SFR_CY, (result & 0x8000u) != 0);
    done(g);
    step(g, (g->cfgr_ms0 ? 3u : 7u) * (g->clsr ? 1u : 2u));
}

/* IBT, LMS (ALT1), SMS (ALT2). */
static void op_ibt(Gsu *g, unsigned op)
{
    unsigned n = op & 15u;
    if (ALT1(g)) {
        unsigned low;
        g->ramaddr = (uint16_t)(pipe(g) << 1);
        low = read_ram(g, g->ramaddr);
        set(g, n, (unsigned)read_ram(g, g->ramaddr ^ 1u) << 8 | low);
    } else if (ALT2(g)) {
        g->ramaddr = (uint16_t)(pipe(g) << 1);
        write_ram(g, g->ramaddr, (uint8_t)g->r[n]);
        write_ram(g, g->ramaddr ^ 1u, (uint8_t)(g->r[n] >> 8));
    } else {
        set(g, n, (unsigned)(int)(int8_t)pipe(g));
    }
    done(g);
}

/* FROM, MOVES (after WITH). */
static void op_from(Gsu *g, unsigned op)
{
    unsigned r;
    if (!(g->sfr & GSU_SFR_B)) {
        g->sreg = op & 15u;
        return;
    }
    r = g->r[op & 15u];
    set_dr(g, r);
    flag(g, GSU_SFR_OV, (r & 0x80u) != 0);
    sz(g, r);
    done(g);
}

static void op_hib(Gsu *g, unsigned op)
{
    unsigned r = SR(g) >> 8;
    CORE_UNUSED(op);
    set_dr(g, r);
    flag(g, GSU_SFR_S, (r & 0x80u) != 0);
    flag(g, GSU_SFR_Z, r == 0);
    done(g);
}

/* OR, XOR; # with ALT2. */
static void op_or(Gsu *g, unsigned op)
{
    unsigned n = ALT2(g) ? op & 15u : g->r[op & 15u];
    unsigned r = (!ALT1(g) ? SR(g) | n : SR(g) ^ n) & 0xFFFFu;
    set_dr(g, r);
    sz(g, r);
    done(g);
}

static void op_inc(Gsu *g, unsigned op)
{
    unsigned n = op & 15u;
    set(g, n, g->r[n] + 1u);
    sz(g, g->r[n]);
    done(g);
}

static void op_dec(Gsu *g, unsigned op)
{
    unsigned n = op & 15u;
    set(g, n, g->r[n] - 1u);
    sz(g, g->r[n]);
    done(g);
}

/* GETC, RAMB (ALT2), ROMB (ALT3). */
static void op_getc(Gsu *g, unsigned op)
{
    CORE_UNUSED(op);
    if (!ALT2(g)) {
        g->colr = color(g, read_rom_buffer(g));
    } else if (!ALT1(g)) {
        sync_ram(g);
        g->rambr = (uint8_t)(SR(g) & 1u);
    } else {
        sync_rom(g);
        g->rombr = (uint8_t)(SR(g) & 0x7Fu);
    }
    done(g);
}

/* GETB, GETBH, GETBL, GETBS. */
static void op_getb(Gsu *g, unsigned op)
{
    unsigned b = read_rom_buffer(g), s = SR(g);
    CORE_UNUSED(op);
    switch ((g->sfr >> 8) & 3u) {
    case 0: set_dr(g, b); break;
    case 1: set_dr(g, b << 8 | (s & 0xFFu)); break;
    case 2: set_dr(g, (s & 0xFF00u) | b); break;
    default: set_dr(g, (unsigned)(int)(int8_t)b & 0xFFFFu); break;
    }
    done(g);
}

/* IWT, LM (ALT1), SM (ALT2). */
static void op_iwt(Gsu *g, unsigned op)
{
    unsigned n = op & 15u, low;
    if (ALT1(g) || ALT2(g)) {
        g->ramaddr = pipe(g);
        g->ramaddr = (uint16_t)(g->ramaddr | pipe(g) << 8);
    }
    if (ALT1(g)) {
        low = read_ram(g, g->ramaddr);
        set(g, n, (unsigned)read_ram(g, g->ramaddr ^ 1u) << 8 | low);
    } else if (ALT2(g)) {
        write_ram(g, g->ramaddr, (uint8_t)g->r[n]);
        write_ram(g, g->ramaddr ^ 1u, (uint8_t)(g->r[n] >> 8));
    } else {
        low = pipe(g);
        set(g, n, (unsigned)pipe(g) << 8 | low);
    }
    done(g);
}

/* The opcodes' handlers, by ranges. */
typedef struct OpRange {
    uint8_t     first, last;
    Instruction run;
} OpRange;

static const OpRange OPCODES[] = {
    { 0x00, 0x00, op_stop }, { 0x01, 0x01, op_nop }, { 0x02, 0x02, op_cache },
    { 0x03, 0x03, op_lsr }, { 0x04, 0x04, op_rol }, { 0x05, 0x0F, op_branch },
    { 0x10, 0x1F, op_to }, { 0x20, 0x2F, op_with }, { 0x30, 0x3B, op_store },
    { 0x3C, 0x3C, op_loop }, { 0x3D, 0x3F, op_alt }, { 0x40, 0x4B, op_load },
    { 0x4C, 0x4C, op_plot }, { 0x4D, 0x4D, op_swap }, { 0x4E, 0x4E, op_color },
    { 0x4F, 0x4F, op_not }, { 0x50, 0x5F, op_add }, { 0x60, 0x6F, op_sub },
    { 0x70, 0x70, op_merge }, { 0x71, 0x7F, op_and }, { 0x80, 0x8F, op_mult },
    { 0x90, 0x90, op_sbk }, { 0x91, 0x94, op_link }, { 0x95, 0x95, op_sex },
    { 0x96, 0x96, op_asr }, { 0x97, 0x97, op_ror }, { 0x98, 0x9D, op_jmp },
    { 0x9E, 0x9E, op_lob }, { 0x9F, 0x9F, op_fmult }, { 0xA0, 0xAF, op_ibt },
    { 0xB0, 0xBF, op_from }, { 0xC0, 0xC0, op_hib }, { 0xC1, 0xCF, op_or },
    { 0xD0, 0xDE, op_inc }, { 0xDF, 0xDF, op_getc }, { 0xE0, 0xEE, op_dec },
    { 0xEF, 0xEF, op_getb }, { 0xF0, 0xFF, op_iwt },
};

static Instruction instructions[256];

static void build_table(void)
{
    size_t i;
    unsigned op;
    if (instructions[0] != NULL) {
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(OPCODES); i++) {
        for (op = OPCODES[i].first; op <= OPCODES[i].last; op++) {
            instructions[op] = OPCODES[i].run;
        }
    }
}

/* ---- Running ------------------------------------------------------------------------- */

void gsu_init(Gsu *g, const uint8_t *rom, uint32_t rom_size, uint8_t *ram, uint32_t ram_size)
{
    uint32_t mask = 1;
    build_table();
    memset(g, 0, sizeof *g);
    while (mask < rom_size) {
        mask <<= 1;
    }
    g->rom = rom;
    g->rom_size = rom_size;
    g->rom_mask = mask - 1u;
    g->ram = ram;
    g->ram_mask = ram_size - 1u;
}

void gsu_power(Gsu *g, uint64_t t)
{
    const uint8_t *rom = g->rom;
    uint8_t *ram = g->ram;
    uint32_t rom_size = g->rom_size, rom_mask = g->rom_mask, ram_mask = g->ram_mask;
    memset(g, 0, sizeof *g);
    g->rom = rom;
    g->rom_size = rom_size;
    g->rom_mask = rom_mask;
    g->ram = ram;
    g->ram_mask = ram_mask;
    g->vcr = 0x04;
    g->pipeline = NOP_OPCODE;
    g->pixel[0].offset = g->pixel[1].offset = 0xFFFFu;
    g->t = g->rom_ready = g->ram_ready = t;
}

/* The opcode prefetched run, the next one fetched. */
CORE_FORCE_INLINE void execute(Gsu *g)
{
    unsigned opcode = g->pipeline;
    g->pipeline = read_opcode(g, g->r[15]);
    g->modified = 0;
    instructions[opcode](g, opcode);
    if (g->modified & R14) {
        update_rom(g);
    }
    if (!(g->modified & R15)) {
        g->r[15]++;
    }
}

/* An instruction while the CPU has the ROM or the RAM: run again from its start once SCMR
 * gives them back if it reached one (waiting meanwhile to `until`). */
static void execute_without(Gsu *g, uint64_t until)
{
    Gsu before;
    memcpy(&before, g, offsetof(Gsu, cache));
    g->refused = false;
    execute(g);
    if (g->refused) {
        memcpy(g, &before, offsetof(Gsu, cache));
        g->refused = false;
        g->waiting = true;
        g->t = until;
    }
}

void gsu_run(Gsu *g, uint64_t until)
{
    while (g->t < until) {
        if (!(g->sfr & GSU_SFR_G) || g->waiting) {
            g->t = until;   /* idle */
            return;
        }
        if (CORE_LIKELY(g->ron && g->ran)) {
            execute(g);
        } else {
            execute_without(g, until);
        }
    }
}

/* ---- The CPU's side ------------------------------------------------------------------- */

static uint8_t read_register(const Gsu *g, unsigned address)
{
    unsigned sfr = (g->sfr & ~GSU_SFR_R) | (g->t < g->rom_ready ? GSU_SFR_R : 0u);
    if (address >= 0x3100u && address <= 0x32FFu) {
        return g->cache[(address - 0x3100u + g->cbr) & 511u];
    }
    if (address <= 0x301Fu) {
        return (uint8_t)(g->r[(address >> 1) & 15u] >> ((address & 1u) << 3));
    }
    switch (address) {
    case 0x3030: return (uint8_t)sfr;
    case 0x3031: return (uint8_t)(sfr >> 8);
    case 0x3034: return g->pbr;
    case 0x3036: return g->rombr;
    case 0x303B: return g->vcr;
    case 0x303C: return g->rambr;
    case 0x303E: return (uint8_t)g->cbr;
    case 0x303F: return (uint8_t)(g->cbr >> 8);
    default: return 0;
    }
}

uint8_t gsu_peek_io(const Gsu *g, unsigned address)
{
    return read_register(g, 0x3000u | (address & 0x3FFu));
}

uint8_t gsu_read_io(Gsu *g, unsigned address)
{
    uint8_t value;
    address = 0x3000u | (address & 0x3FFu);
    value = read_register(g, address);
    if (address == 0x3031u) {
        g->sfr &= (uint16_t)~GSU_SFR_IRQ;
        g->irq_raised = false;
    }
    return value;
}

void gsu_write_io(Gsu *g, unsigned address, uint8_t value)
{
    address = 0x3000u | (address & 0x3FFu);
    if (address >= 0x3100u && address <= 0x32FFu) {
        unsigned at = (address - 0x3100u + g->cbr) & 511u;
        g->cache[at] = value;
        if ((at & 15u) == 15u) {
            g->cache_valid |= 1u << (at >> 4);
        }
        return;
    }
    if (address <= 0x301Fu) {
        unsigned n = (address >> 1) & 15u;
        g->r[n] = (uint16_t)((address & 1u) ? (g->r[n] & 0xFFu) | value << 8
                                            : (g->r[n] & 0xFF00u) | value);
        if (n == 14u) {
            update_rom(g);
            g->refused = false;   /* not an instruction's: the ROM's byte is the same later */
        }
        if (address == 0x301Fu) {
            g->sfr |= GSU_SFR_G;
        }
        return;
    }
    switch (address) {
    case 0x3030: {
        bool go = (g->sfr & GSU_SFR_G) != 0;
        g->sfr = (uint16_t)((g->sfr & 0xFF00u) | value);
        if (go && !(g->sfr & GSU_SFR_G)) {
            g->cbr = 0;
            flush_cache(g);
        }
        break;
    }
    case 0x3031: g->sfr = (uint16_t)((g->sfr & 0x00FFu) | value << 8); break;
    case 0x3033: g->bramr = (value & 1u) != 0; break;
    case 0x3034: g->pbr = (uint8_t)(value & 0x7Fu); flush_cache(g); break;
    case 0x3037:
        g->cfgr_irq = (value & 0x80u) != 0;
        g->cfgr_ms0 = (value & 0x20u) != 0;
        break;
    case 0x3038: g->scbr = value; break;
    case 0x3039: g->clsr = (value & 1u) != 0; break;
    case 0x303A:
        g->ht = ((value & 0x20u) ? 2u : 0u) | ((value & 0x04u) ? 1u : 0u);
        g->ron = (value & 0x10u) != 0;
        g->ran = (value & 0x08u) != 0;
        g->md = value & 3u;
        g->waiting = false;   /* the access it waits for tried again */
        break;
    default: break;
    }
}
