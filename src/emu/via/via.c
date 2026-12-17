/*
 * emu/via/via.c - The MOS 6522 VIA (see via.h).
 */
#include "emu/via/via.h"

#include <string.h>

#define NEVER EMU_TIME_NEVER

/* PCR's modes of CA2 and CB2. */
enum {
    C2_IN_FALL, C2_INDEPENDENT_FALL, C2_IN_RISE, C2_INDEPENDENT_RISE,
    C2_HANDSHAKE, C2_PULSE, C2_LOW, C2_HIGH
};

/* Each side's (0: A, 1: B) flags. */
static const uint8_t FLAG_C1[2] = { VIA_INT_CA1, VIA_INT_CB1 };
static const uint8_t FLAG_C2[2] = { VIA_INT_CA2, VIA_INT_CB2 };

#define ACR_PA_LATCH  0x01u
#define ACR_PB_LATCH  0x02u
#define ACR_T2_PULSES 0x20u
#define ACR_T1_FREE   0x40u
#define ACR_T1_PB7    0x80u

static unsigned c2_mode(const Via *v, unsigned side)
{
    return (v->pcr >> (side == 0 ? 1u : 5u)) & 7u;
}

static bool c1_rises(const Via *v, unsigned side)
{
    return (v->pcr & (side == 0 ? 0x01u : 0x10u)) != 0;
}

static void set_out2(Via *v, unsigned side, bool high)
{
    if (v->out2[side] != high) {
        v->out2[side] = high;
        if (v->bus.control != NULL) {
            v->bus.control(v->bus.user, side == 0 ? VIA_CA2 : VIA_CB2, high);
        }
    }
}

uint8_t via_port_out(const Via *v, unsigned port)
{
    uint8_t out = (uint8_t)((v->or_[port] & v->ddr[port]) | (uint8_t)~v->ddr[port]);
    if (port == 1u && (v->acr & ACR_T1_PB7) != 0) {
        out = (uint8_t)((out & 0x7Fu) | (v->pb7 ? 0x80u : 0u));
    }
    return out;
}

static uint8_t pins(const Via *v, unsigned port)
{
    uint8_t driven = via_port_out(v, port);
    return v->bus.in != NULL ? v->bus.in(v->bus.user, port, driven) : 0xFFu;
}

/* A change of what a port drives, told; PB6's fall counted by timer 2. */
static void outputs_changed(Via *v, unsigned port, uint8_t before)
{
    uint8_t after = via_port_out(v, port);
    if (after == before) {
        return;
    }
    if (port == 1u && (before & ~after & 0x40u) != 0) {
        via_count_pb6(v, v->now);
    }
    if (v->bus.out != NULL) {
        v->bus.out(v->bus.user, port, after);
    }
}

/* ---- Timers --------------------------------------------------------------------- */

static uint16_t t1_value(const Via *v, EmuTime now)
{
    return now == v->t1_last ? 0xFFFFu : (uint16_t)(v->t1_next - now - 1u);
}

static uint16_t t2_value(const Via *v, EmuTime now)
{
    return (v->acr & ACR_T2_PULSES) != 0 ? v->t2_count : (uint16_t)(v->t2_next - now - 1u);
}

void via_sync(Via *v, EmuTime now)
{
    unsigned side;
    if (now >= v->t1_next) {
        uint64_t period = (uint64_t)v->t1_latch + 2u;
        uint64_t n = (now - v->t1_next) / period + 1u;
        uint8_t before = via_port_out(v, 1);
        v->t1_last = v->t1_next + (n - 1u) * period;
        v->t1_next = v->t1_last + period;
        if ((v->acr & ACR_T1_FREE) != 0) {
            v->pb7 ^= (n & 1u) != 0;
        } else if (v->t1_armed) {
            v->pb7 = true;
        }
        if (v->t1_armed) {
            v->ifr |= VIA_INT_T1;
            v->t1_armed = (v->acr & ACR_T1_FREE) != 0;
        }
        v->now = now;
        outputs_changed(v, 1, before);
    }
    if (v->t2_armed && (v->acr & ACR_T2_PULSES) == 0 && now >= v->t2_next) {
        v->ifr |= VIA_INT_T2;
        v->t2_armed = false;
    }
    for (side = 0; side < 2u; side++) {
        if (now >= v->pulse_end[side]) {
            v->pulse_end[side] = NEVER;
            set_out2(v, side, true);
        }
    }
    v->now = now;
}

void via_count_pb6(Via *v, EmuTime now)
{
    via_sync(v, now);
    if ((v->acr & ACR_T2_PULSES) != 0) {
        v->t2_count--;
        if (v->t2_count == 0 && v->t2_armed) {
            v->ifr |= VIA_INT_T2;
            v->t2_armed = false;
        }
    }
}

/* ---- The ports' handshakes ----------------------------------------------------- */

/* Port `side` read or written: its flags cleared (CA2's, CB2's unless independent), its
 * handshake or pulse started (port B's on a write only). */
static void port_accessed(Via *v, unsigned side, bool write)
{
    unsigned mode = c2_mode(v, side);
    v->ifr &= (uint8_t)~FLAG_C1[side];
    if (mode != C2_INDEPENDENT_FALL && mode != C2_INDEPENDENT_RISE) {
        v->ifr &= (uint8_t)~FLAG_C2[side];
    }
    if ((mode == C2_HANDSHAKE || mode == C2_PULSE) && (side == 0 || write)) {
        set_out2(v, side, false);
        v->pulse_end[side] = mode == C2_PULSE ? v->now + 1u : NEVER;
    }
}

static uint8_t read_port(const Via *v, unsigned side)
{
    uint8_t in = (v->acr & (side == 0 ? ACR_PA_LATCH : ACR_PB_LATCH)) != 0 ? v->latched[side]
                                                                          : pins(v, side);
    if (side == 0) {
        return in;
    }
    in = (uint8_t)((v->or_[1] & v->ddr[1]) | (in & (uint8_t)~v->ddr[1]));
    if ((v->acr & ACR_T1_PB7) != 0) {
        in = (uint8_t)((in & 0x7Fu) | (v->pb7 ? 0x80u : 0u));
    }
    return in;
}

/* ---- Registers ------------------------------------------------------------------ */

static bool irq_low(const Via *v)
{
    return (v->ifr & v->ier & 0x7Fu) != 0;
}

/* A register's value, the chip counted up to `now`. */
static uint8_t value_of(const Via *v, unsigned reg, EmuTime now)
{
    switch (reg & 0x0Fu) {
    case VIA_ORB:  return read_port(v, 1);
    case VIA_ORA:
    case VIA_ORA_NH: return read_port(v, 0);
    case VIA_DDRB: return v->ddr[1];
    case VIA_DDRA: return v->ddr[0];
    case VIA_T1CL: return (uint8_t)t1_value(v, now);
    case VIA_T1CH: return (uint8_t)(t1_value(v, now) >> 8);
    case VIA_T1LL: return (uint8_t)v->t1_latch;
    case VIA_T1LH: return (uint8_t)(v->t1_latch >> 8);
    case VIA_T2CL: return (uint8_t)t2_value(v, now);
    case VIA_T2CH: return (uint8_t)(t2_value(v, now) >> 8);
    case VIA_SR:   return v->sr;
    case VIA_ACR:  return v->acr;
    case VIA_PCR:  return v->pcr;
    case VIA_IFR:  return (uint8_t)(v->ifr | (irq_low(v) ? VIA_INT_IRQ : 0u));
    default:       return (uint8_t)(v->ier | 0x80u);
    }
}

uint8_t via_peek(const Via *v, unsigned reg, EmuTime now)
{
    Via copy = *v;
    copy.bus.out = NULL;
    copy.bus.control = NULL;
    via_sync(&copy, now);
    return value_of(&copy, reg, now);
}

uint8_t via_read(Via *v, unsigned reg, EmuTime now)
{
    uint8_t value;
    via_sync(v, now);
    value = value_of(v, reg, now);
    switch (reg & 0x0Fu) {
    case VIA_ORB:  port_accessed(v, 1, false); break;
    case VIA_ORA:  port_accessed(v, 0, false); break;
    case VIA_T1CL: v->ifr &= (uint8_t)~VIA_INT_T1; break;
    case VIA_T2CL: v->ifr &= (uint8_t)~VIA_INT_T2; break;
    case VIA_SR:   v->ifr &= (uint8_t)~VIA_INT_SR; break;
    default:       break;
    }
    return value;
}

/* PCR written: CA2's and CB2's outputs as their modes hold them (high unless held low). */
static void write_pcr(Via *v, uint8_t value)
{
    unsigned side;
    v->pcr = value;
    for (side = 0; side < 2u; side++) {
        unsigned mode = c2_mode(v, side);
        v->pulse_end[side] = NEVER;
        set_out2(v, side, mode != C2_LOW);
    }
}

/* ACR written: timer 2 kept counting from where it is across its modes; PB7 told. */
static void write_acr(Via *v, uint8_t value, EmuTime now)
{
    uint8_t before = via_port_out(v, 1);
    uint16_t t2 = t2_value(v, now);
    v->acr = value;
    if ((value & ACR_T2_PULSES) != 0) {
        v->t2_count = t2;
    } else {
        v->t2_next = now + t2 + 1u;
    }
    outputs_changed(v, 1, before);
}

void via_write(Via *v, unsigned reg, uint8_t value, EmuTime now)
{
    uint8_t before;
    via_sync(v, now);
    switch (reg & 0x0Fu) {
    case VIA_ORB:
    case VIA_ORA:
    case VIA_ORA_NH:
    case VIA_DDRB:
    case VIA_DDRA: {
        static const uint8_t PORT_OF[4] = { 1, 0, 1, 0 };
        unsigned r = reg & 0x0Fu, port = r == VIA_ORA_NH ? 0u : PORT_OF[r];
        before = via_port_out(v, port);
        if (r == VIA_DDRB || r == VIA_DDRA) {
            v->ddr[port] = value;
        } else {
            v->or_[port] = value;
            if (r != VIA_ORA_NH) {
                port_accessed(v, port, true);
            }
        }
        outputs_changed(v, port, before);
        break;
    }
    case VIA_T1CL:
    case VIA_T1LL:
        v->t1_latch = (uint16_t)((v->t1_latch & 0xFF00u) | value);
        break;
    case VIA_T1CH:
        before = via_port_out(v, 1);
        v->t1_latch = (uint16_t)((v->t1_latch & 0x00FFu) | value << 8);
        v->t1_next = now + v->t1_latch + 2u;
        v->t1_last = NEVER;
        v->t1_armed = true;
        v->pb7 = false;
        v->ifr &= (uint8_t)~VIA_INT_T1;
        outputs_changed(v, 1, before);
        break;
    case VIA_T1LH:
        v->t1_latch = (uint16_t)((v->t1_latch & 0x00FFu) | value << 8);
        v->ifr &= (uint8_t)~VIA_INT_T1;
        break;
    case VIA_T2CL:
        v->t2_latch = (uint16_t)((v->t2_latch & 0xFF00u) | value);
        break;
    case VIA_T2CH:
        v->t2_latch = (uint16_t)((v->t2_latch & 0x00FFu) | value << 8);
        v->t2_next = now + v->t2_latch + 2u;
        v->t2_count = v->t2_latch;
        v->t2_armed = true;
        v->ifr &= (uint8_t)~VIA_INT_T2;
        break;
    case VIA_SR:
        v->sr = value;
        v->ifr &= (uint8_t)~VIA_INT_SR;
        break;
    case VIA_ACR:
        write_acr(v, value, now);
        break;
    case VIA_PCR:
        write_pcr(v, value);
        break;
    case VIA_IFR:
        v->ifr &= (uint8_t)~(value & 0x7Fu);
        break;
    default:
        if ((value & 0x80u) != 0) {
            v->ier |= (uint8_t)(value & 0x7Fu);
        } else {
            v->ier &= (uint8_t)~(value & 0x7Fu);
        }
        break;
    }
}

/* ---- Lines ---------------------------------------------------------------------- */

void via_set_line(Via *v, unsigned line, bool high, EmuTime now)
{
    unsigned side = line >= VIA_CB1 ? 1u : 0u;
    bool c1 = line == VIA_CA1 || line == VIA_CB1, rose = high && !v->line[line];
    if (v->line[line] == high) {
        return;
    }
    via_sync(v, now);
    v->line[line] = high;
    if (c1) {
        if (rose != c1_rises(v, side)) {
            return;
        }
        v->ifr |= FLAG_C1[side];
        v->latched[side] = pins(v, side);
        if (c2_mode(v, side) == C2_HANDSHAKE) {
            set_out2(v, side, true);
        }
    } else {
        unsigned mode = c2_mode(v, side);
        if (mode <= C2_INDEPENDENT_RISE && rose == ((mode & 2u) != 0)) {
            v->ifr |= FLAG_C2[side];
        }
    }
}

bool via_control_out(const Via *v, unsigned line, EmuTime now)
{
    unsigned side = line == VIA_CB2 ? 1u : 0u;
    return v->out2[side] || now >= v->pulse_end[side];
}

EmuTime via_irq_at(const Via *v)
{
    EmuTime at = NEVER;
    if (irq_low(v)) {
        return v->now;
    }
    if (v->t1_armed && (v->ier & VIA_INT_T1) != 0) {
        at = v->t1_next;
    }
    if (v->t2_armed && (v->acr & ACR_T2_PULSES) == 0 && (v->ier & VIA_INT_T2) != 0) {
        at = CORE_MIN(at, v->t2_next);
    }
    return at;
}

/* ---- Life ----------------------------------------------------------------------- */

void via_init(Via *v, const ViaBus *bus)
{
    memset(v, 0, sizeof *v);
    v->bus = *bus;
    v->t1_latch = 0xFFFFu;
    v->t2_latch = 0xFFFFu;
    v->t1_next = 0x10000u;
    v->t1_last = NEVER;
    v->t2_next = 0x10000u;
    v->pb7 = true;
    v->out2[0] = v->out2[1] = true;
    v->line[0] = v->line[1] = v->line[2] = v->line[3] = true;
    v->pulse_end[0] = v->pulse_end[1] = NEVER;
}

void via_reset(Via *v, EmuTime now)
{
    uint8_t before[2];
    via_sync(v, now);
    before[0] = via_port_out(v, 0);
    before[1] = via_port_out(v, 1);
    memset(v->or_, 0, sizeof v->or_);
    memset(v->ddr, 0, sizeof v->ddr);
    v->sr = v->acr = v->ifr = v->ier = 0;
    v->t1_armed = v->t2_armed = false;
    v->pb7 = true;
    write_pcr(v, 0);
    outputs_changed(v, 0, before[0]);
    outputs_changed(v, 1, before[1]);
}
