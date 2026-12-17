/*
 * emu/snes/snes_cx4.c - The Cx4's board (see snes_cx4.h).
 */
#include "emu/snes/snes_cx4.h"

#define CX4_HZ 20000000u

const SnesFirmware snes_cx4_firmware = {
    "Cx4", "cx4.rom", 3072, "a002f4efba42775a31185d443f3ed1790b0e949a", 0, CX4_HZ
};

/* ---- The chip's bus (as ares's LoROM board) ---------------------------------------------- */

static bool rom_address(uint32_t address, uint32_t *offset)
{
    if ((address & 0x408000u) == 0x008000u || (address & 0xC00000u) == 0xC00000u) {
        *offset = ((address & 0x3F0000u) >> 1 | (address & 0x7FFFu)) & 0x1FFFFFu;
        return true;
    }
    return false;
}

static bool ram_address(uint32_t address, uint32_t *offset)
{
    if ((address & 0xF88000u) == 0x700000u) {
        *offset = ((address & 0x070000u) >> 1 | (address & 0x7FFFu)) & 0x3FFFFu;
        return true;
    }
    return false;
}

static bool io_address(uint32_t address)
{
    return (address & 0x40EC00u) == 0x006C00u;
}

static bool data_ram_address(uint32_t address)
{
    return (address & 0x40E000u) == 0x006000u && (address & 0x0C00u) != 0x0C00u;
}

static uint8_t data_ram_read(const SnesCx4 *x, uint32_t address, uint8_t bus)
{
    address &= 0xFFFu;
    return address < HG51B_DATA_RAM ? x->chip.data_ram[address] : bus;
}

static void data_ram_write(SnesCx4 *x, uint32_t address, uint8_t value)
{
    address &= 0xFFFu;
    if (address < HG51B_DATA_RAM) {
        x->chip.data_ram[address] = value;
    }
}

static uint8_t chip_read(void *user, uint32_t address)
{
    SnesCx4 *x = (SnesCx4 *)user;
    uint32_t offset;
    if (rom_address(address, &offset)) {
        return x->rom[emu_rom_mirror(offset, x->rom_size)];
    }
    if (ram_address(address, &offset)) {
        return x->ram != NULL ? x->ram[emu_rom_mirror(offset, x->ram_size)] : 0;
    }
    if (data_ram_address(address)) {
        return data_ram_read(x, address, 0);
    }
    return io_address(address) ? hg51b_read_io(&x->chip, address) : 0;
}

static void chip_write(void *user, uint32_t address, uint8_t value)
{
    SnesCx4 *x = (SnesCx4 *)user;
    uint32_t offset;
    if (rom_address(address, &offset)) {
        return;
    }
    if (ram_address(address, &offset)) {
        if (x->ram != NULL) {
            x->ram[emu_rom_mirror(offset, x->ram_size)] = value;
        }
    } else if (data_ram_address(address)) {
        data_ram_write(x, address, value);
    } else if (io_address(address)) {
        hg51b_write_io(&x->chip, address, value);
    }
}

static unsigned chip_area(void *user, uint32_t address)
{
    uint32_t offset;
    CORE_UNUSED(user);
    if (rom_address(address, &offset)) {
        return HG51B_ROM;
    }
    return ram_address(address, &offset) ? HG51B_RAM : HG51B_OTHER;
}

/* ---- The board -------------------------------------------------------------------------- */

void snes_cx4_init(SnesCx4 *x, const uint8_t *rom, uint32_t rom_size, uint8_t *ram,
                   uint32_t ram_size, const uint8_t *firmware, uint64_t master_hz)
{
    Hg51bBus bus;
    x->rom = rom;
    x->rom_size = rom_size;
    x->ram = ram_size != 0 ? ram : NULL;
    x->ram_size = ram_size;
    bus.user = x;
    bus.read = chip_read;
    bus.write = chip_write;
    bus.area = chip_area;
    hg51b_init(&x->chip, &bus, firmware);
    emu_clock_init(&x->clock, CX4_HZ, 1, master_hz);
    x->base = 0;
}

void snes_cx4_reset(SnesCx4 *x, EmuTime now)
{
    x->chip.t = 0;
    hg51b_power(&x->chip);
    x->base = emu_clock_ticks(&x->clock, now);
}

void snes_cx4_catch_up(SnesCx4 *x, EmuTime now)
{
    uint64_t to = emu_clock_ticks(&x->clock, now) - x->base;
    if (to > x->chip.t) {
        hg51b_run(&x->chip, to);
    }
}

bool snes_cx4_running(const SnesCx4 *x)
{
    return hg51b_running(&x->chip);
}

bool snes_cx4_busy(const SnesCx4 *x)
{
    return hg51b_busy(&x->chip);
}

EmuTime snes_cx4_irq_at(const SnesCx4 *x)
{
    return x->chip.irq_line ? emu_clock_time(&x->clock, x->base + x->chip.irq_t) : EMU_TIME_NEVER;
}

uint8_t snes_cx4_read(SnesCx4 *x, unsigned offset, uint8_t bus, EmuTime now)
{
    snes_cx4_catch_up(x, now);
    if ((offset & 0x0C00u) == 0x0C00u) {
        return hg51b_read_io(&x->chip, offset);
    }
    return data_ram_read(x, offset, bus);
}

void snes_cx4_write(SnesCx4 *x, unsigned offset, uint8_t value, EmuTime now)
{
    snes_cx4_catch_up(x, now);
    if ((offset & 0x0C00u) == 0x0C00u) {
        hg51b_write_io(&x->chip, offset, value);
    } else {
        data_ram_write(x, offset, value);
    }
}

uint8_t snes_cx4_read_rom(SnesCx4 *x, uint32_t offset, uint8_t bus)
{
    if ((offset & 0xBFFFC0u) == 0x007FC0u) {   /* 00h:FFC0h-FFFFh: its 7F40h-7F7Fh */
        return hg51b_read_io(&x->chip, 0x340u | (offset & 0x3Fu));
    }
    return bus;
}
