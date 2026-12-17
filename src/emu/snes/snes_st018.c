/*
 * emu/snes/snes_st018.c - The ST018's board (see snes_st018.h).
 */
#include "emu/snes/snes_st018.h"

#include <string.h>

#define ST018_HZ    21440000u
#define READY_DELAY 65536u

const SnesFirmware snes_st018_firmware = {
    "ST018", "st018.rom", SNES_ST018_PROGRAM + SNES_ST018_DATA,
    "91383b92745cc7cc4f15409ac5bc2c2f699a43f1", 0, ST018_HZ
};

static uint8_t status(const SnesSt018 *s)
{
    return (uint8_t)(s->to_cpu.ready | s->signal << 2 | s->to_arm.ready << 3 | s->ready << 7);
}

/* ---- The ARM's bus: its registers at 40000000h, open bus or a constant elsewhere --------- */

static uint32_t arm_read(void *user, uint32_t address, unsigned size)
{
    SnesSt018 *s = (SnesSt018 *)user;
    CORE_UNUSED(size);
    switch (address >> 29) {
    case 2:
        switch (address & 0x3Fu) {
        case 0x10:
            if (s->to_arm.ready) {
                s->to_arm.ready = false;
                return s->to_arm.data;
            }
            return 0;
        case 0x20: return status(s);
        default: return 0;
        }
    case 3: return 0x40404001u;
    default: return arm_peek(&s->arm, s->arm.r[15]);   /* the word being fetched */
    }
}

static void arm_write(void *user, uint32_t address, uint32_t value, unsigned size)
{
    SnesSt018 *s = (SnesSt018 *)user;
    CORE_UNUSED(size);
    if (address >> 29 != 2u) {
        return;
    }
    switch (address & 0x3Fu) {
    case 0x00:
        s->to_cpu.ready = true;
        s->to_cpu.data = (uint8_t)value;
        break;
    case 0x10: s->signal = true; break;
    default: break;   /* the timer (20h-2Ch): nothing reads it */
    }
}

/* ---- The board ------------------------------------------------------------------------------ */

static void restart(SnesSt018 *s)
{
    uint64_t t = s->arm.t;
    arm_reset(&s->arm);
    s->arm.t = t;
    s->ready = false;
    s->signal = false;
    s->to_arm.ready = s->to_cpu.ready = false;
    s->ready_at = t + READY_DELAY;
}

void snes_st018_init(SnesSt018 *s, uint8_t *firmware, uint64_t master_hz)
{
    ArmBus bus;
    bus.user = s;
    bus.read = arm_read;
    bus.write = arm_write;
    arm_init(&s->arm, &bus);
    arm_set_region(&s->arm, 0, firmware, SNES_ST018_PROGRAM - 1u, false);
    arm_set_region(&s->arm, 5, firmware + SNES_ST018_PROGRAM, SNES_ST018_DATA - 1u, false);
    arm_set_region(&s->arm, 7, s->ram, SNES_ST018_RAM - 1u, true);
    emu_clock_init(&s->clock, ST018_HZ, 1, master_hz);
    s->base = 0;
}

void snes_st018_reset(SnesSt018 *s, EmuTime now)
{
    memset(s->ram, 0, sizeof s->ram);
    s->arm.t = 0;
    s->base = emu_clock_ticks(&s->clock, now);
    s->reset = false;
    restart(s);
}

void snes_st018_catch_up(SnesSt018 *s, EmuTime now)
{
    uint64_t to = emu_clock_ticks(&s->clock, now) - s->base;
    if (to <= s->arm.t) {
        return;
    }
    if (s->reset) {   /* held */
        s->arm.t = to;
        s->ready_at = to + READY_DELAY;
        return;
    }
    if (!s->ready) {
        if (to < s->ready_at) {
            s->arm.t = to;
            return;
        }
        s->arm.t = s->ready_at;
        s->ready = true;
    }
    arm_run(&s->arm, to);
}

uint8_t snes_st018_read(SnesSt018 *s, unsigned offset, EmuTime now)
{
    uint8_t value = 0;
    snes_st018_catch_up(s, now);
    switch (offset & 6u) {
    case 0:
        if (s->to_cpu.ready) {
            s->to_cpu.ready = false;
            value = s->to_cpu.data;
        }
        break;
    case 2: s->signal = false; break;
    case 4: value = status(s); break;
    default: break;
    }
    return value;
}

void snes_st018_write(SnesSt018 *s, unsigned offset, uint8_t value, EmuTime now)
{
    snes_st018_catch_up(s, now);
    switch (offset & 6u) {
    case 2:
        s->to_arm.ready = true;
        s->to_arm.data = value;
        break;
    case 4:
        if (!s->reset && (value & 1u)) {
            restart(s);
        }
        s->reset = (value & 1u) != 0;
        break;
    default: break;
    }
}
