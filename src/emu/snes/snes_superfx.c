/*
 * emu/snes/snes_superfx.c - The Super FX's boards (see snes_superfx.h).
 */
#include "emu/snes/snes_superfx.h"

/* What the CPU reads from the ROM while the GSU has it: the vectors to 0100h-010Ch. */
static const uint8_t VECTORS[16] = {
    0x00, 0x01, 0x00, 0x01, 0x04, 0x01, 0x00, 0x01, 0x00, 0x01, 0x08, 0x01, 0x00, 0x01, 0x0C, 0x01,
};

void snes_superfx_init(SnesSuperFx *fx, const uint8_t *rom, uint32_t rom_size, uint8_t *ram,
                       uint32_t ram_size, uint64_t master_hz)
{
    gsu_init(&fx->gsu, rom, rom_size, ram, ram_size);
    emu_clock_init(&fx->clock, SNES_SUPERFX_HZ, 1, master_hz);
}

void snes_superfx_reset(SnesSuperFx *fx, EmuTime now)
{
    gsu_power(&fx->gsu, emu_clock_ticks(&fx->clock, now));
}

void snes_superfx_catch_up(SnesSuperFx *fx, EmuTime now)
{
    gsu_run(&fx->gsu, emu_clock_ticks(&fx->clock, now));
}

bool snes_superfx_running(const SnesSuperFx *fx)
{
    return (fx->gsu.sfr & GSU_SFR_G) != 0;
}

bool snes_superfx_has_rom(const SnesSuperFx *fx)
{
    return snes_superfx_running(fx) && fx->gsu.ron;
}

EmuTime snes_superfx_irq_at(const SnesSuperFx *fx)
{
    return fx->gsu.irq_raised ? emu_clock_time(&fx->clock, fx->gsu.irq_at) : EMU_TIME_NEVER;
}

uint8_t snes_superfx_read(SnesSuperFx *fx, unsigned address, EmuTime now)
{
    snes_superfx_catch_up(fx, now);
    return gsu_read_io(&fx->gsu, address);
}

void snes_superfx_write(SnesSuperFx *fx, unsigned address, uint8_t value, EmuTime now)
{
    snes_superfx_catch_up(fx, now);
    gsu_write_io(&fx->gsu, address, value);
}

uint8_t snes_superfx_read_rom(SnesSuperFx *fx, uint32_t address, uint32_t offset, EmuTime now)
{
    snes_superfx_catch_up(fx, now);
    return snes_superfx_has_rom(fx) ? VECTORS[address & 15u] : fx->gsu.rom[offset];
}

uint8_t snes_superfx_read_ram(SnesSuperFx *fx, uint32_t offset, uint8_t bus, EmuTime now)
{
    snes_superfx_catch_up(fx, now);
    return snes_superfx_running(fx) && fx->gsu.ran ? bus : fx->gsu.ram[offset];
}

void snes_superfx_write_ram(SnesSuperFx *fx, uint32_t offset, uint8_t value, EmuTime now)
{
    snes_superfx_catch_up(fx, now);
    fx->gsu.ram[offset] = value;
}
