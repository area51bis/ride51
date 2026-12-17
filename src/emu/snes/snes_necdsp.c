/*
 * emu/snes/snes_necdsp.c - NEC's DSPs on SNES cartridges (see snes_necdsp.h).
 */
#include "emu/snes/snes_necdsp.h"

#include <string.h>

#define DSP_HZ   7600000u
#define ST010_HZ 11000000u
#define ST011_HZ 15000000u
#define SIZE_7725  8192u    /* 2048 words of program, 1024 of data */
#define SIZE_96050 53248u   /* 16384, 2048 */

/* The good dumps (the program's words 3 bytes, then the data's 2, little-endian; their
 * contents MAME's dsp*.bin and st01*.bin). */
static const SnesFirmware FIRMWARES[] = {
    { "DSP-1", "dsp1.rom", SIZE_7725, "188d471fefea71eb53f0ee7064697ff0971b1014",
      UPD7725_REV_7725, DSP_HZ },
    { "DSP-1B", "dsp1b.rom", SIZE_7725, "78b724811f5f18d8c67669d9390397eb1a47a5e2",
      UPD7725_REV_7725, DSP_HZ },
    { "DSP-2", "dsp2.rom", SIZE_7725, "198c4b1c3bfc6d69e734c5957af3dbfa26238dfb",
      UPD7725_REV_7725, DSP_HZ },
    { "DSP-3", "dsp3.rom", SIZE_7725, "558da7cb3bd3876a6ca693661ffc6c110e948cf9",
      UPD7725_REV_7725, DSP_HZ },
    { "DSP-4", "dsp4.rom", SIZE_7725, "af6478aecb6f1b67177e79c82ca04c56250a8c72",
      UPD7725_REV_7725, DSP_HZ },
    { "ST010", "st010.rom", SIZE_96050, "6472828403de3589433a906e2c3f3d274c0ff008",
      UPD7725_REV_96050, ST010_HZ },
    { "ST011", "st011.rom", SIZE_96050, "fecbae2cec76c710422486baa186ffa7ca1cf925",
      UPD7725_REV_96050, ST011_HZ },
};

enum { DSP1, DSP1B, DSP2, DSP3, DSP4, ST010, ST011 };

/* The games whose title names their chip; the rest of each board's: DSP-1B, ST010. */
typedef struct TitleChip {
    const char *title;   /* as the header has it, trailing spaces cut */
    unsigned    firmware;
} TitleChip;

static const TitleChip TITLES[] = {
    { "PILOTWINGS", DSP1 },
    { "DUNGEON MASTER", DSP2 },
    { "SD\xB6\xDE\xDD\xC0\xDE\xD1GX", DSP3 },   /* SD Gundam GX, its kana JIS X 0201 */
    { "PLANETS CHAMP TG3000", DSP4 },
    { "TOP GEAR 3000", DSP4 },
    { "EXHAUST HEAT2", ST010 },
    { "F1 ROC II", ST010 },
    { "2DAN MORITA SHOUGI", ST011 },
};

const SnesFirmware *snes_necdsp_firmware(const uint8_t *title, bool upd96050)
{
    size_t length = SNES_CART_TITLE_SIZE, i;
    while (length > 0 && title[length - 1u] == ' ') {
        length--;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(TITLES); i++) {
        const SnesFirmware *f = &FIRMWARES[TITLES[i].firmware];
        if (strlen(TITLES[i].title) == length && memcmp(TITLES[i].title, title, length) == 0 &&
            (f->variant == UPD7725_REV_96050) == upd96050) {
            return f;
        }
    }
    return &FIRMWARES[upd96050 ? ST010 : DSP1B];
}

void snes_necdsp_init(SnesNecDsp *dsp, const SnesFirmware *firmware, const uint8_t *data,
                      uint8_t *ram, uint64_t master_hz)
{
    upd7725_init(&dsp->chip, (Upd7725Revision)firmware->variant);
    upd7725_load(&dsp->chip, data);
    if (ram != NULL) {
        upd7725_set_ram(&dsp->chip, ram);
    }
    emu_clock_init(&dsp->clock, firmware->hz, 1, master_hz);
    dsp->base = dsp->done = 0;
}

void snes_necdsp_reset(SnesNecDsp *dsp, EmuTime now)
{
    upd7725_reset(&dsp->chip);
    dsp->base = emu_clock_ticks(&dsp->clock, now);
    dsp->done = 0;
}

void snes_necdsp_catch_up(SnesNecDsp *dsp, EmuTime now)
{
    uint64_t to = emu_clock_ticks(&dsp->clock, now) - dsp->base;
    if (to > dsp->done) {
        upd7725_run(&dsp->chip, to - dsp->done);
        dsp->done = to;
    }
}

uint8_t snes_necdsp_read(SnesNecDsp *dsp, unsigned port, EmuTime now)
{
    snes_necdsp_catch_up(dsp, now);
    return port != 0 ? upd7725_read_sr(&dsp->chip) : upd7725_read_dr(&dsp->chip);
}

void snes_necdsp_write(SnesNecDsp *dsp, unsigned port, uint8_t value, EmuTime now)
{
    snes_necdsp_catch_up(dsp, now);
    if (port == 0) {   /* SR: read-only */
        upd7725_write_dr(&dsp->chip, value);
    }
}

uint8_t snes_necdsp_read_ram(SnesNecDsp *dsp, unsigned offset, EmuTime now)
{
    snes_necdsp_catch_up(dsp, now);
    return upd7725_read_ram(&dsp->chip, offset);
}

void snes_necdsp_write_ram(SnesNecDsp *dsp, unsigned offset, uint8_t value, EmuTime now)
{
    snes_necdsp_catch_up(dsp, now);
    upd7725_write_ram(&dsp->chip, offset, value);
}
