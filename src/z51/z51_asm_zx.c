/*
 * z51/z51_asm_zx.c - Where the assembler's bytes go, and the Spectrum
 * (see z51_asm_internal.h).
 *
 * DEVICE ZXSPECTRUM48 leaves the memory, and its .sna the registers, as the
 * 48K's ROM leaves them where RANDOMIZE USR enters a program after CLEAR
 * ramtop: the program can use the ROM (RST 10h...) and go back to BASIC
 * with RET. The tables are what the ROM makes, read from the emulator
 * running it (test_z51's test_device_as_the_rom). DEVICE ZXSPECTRUM128
 * has the same (the 48K's, as BASIC 48 has them).
 */
#include "z51/z51_asm_internal.h"

#include "core/alloc.h"
#include "fileformat/zx/fmt_zx_sna.h"

#include <string.h>

#define ZX_SYSVARS 0x5C00u
#define ZX_UDG     0xFF58u

/* The system variables, 5C00h on, as the 48K's ROM leaves them where RANDOMIZE USR 32768,
 * typed after CLEAR, enters the program (test_z51's test_device_as_the_rom runs the ROM to
 * prove it): its line still in E_LINE, the keyboard's state after its ENTER. FRAMES is 0;
 * RAMTOP and ERR_SP are the device's (z51_asm_zx_init_memory). */
static const uint8_t ZX_SYSVARS_DATA[256] = {
    0xff, 0x00, 0x00, 0x00, 0x0d, 0x05, 0x22, 0x0d, 0x0d, 0x23, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x06, 0x00, 0x0b, 0x00, 0x01, 0x00, 0x01, 0x00, 0x06, 0x00, 0x10, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3c, 0x40, 0x00, 0xff, 0xcc, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xff, 0xfe, 0xff, 0x01, 0x38, 0x00, 0x00, 0xcb, 0x5c, 0x00, 0x00, 0xb6,
    0x5c, 0xb6, 0x5c, 0xcb, 0x5c, 0xda, 0x5c, 0xca, 0x5c, 0xcc, 0x5c, 0xd3, 0x5c, 0xd9, 0x5c, 0x00,
    0x00, 0xdb, 0x5c, 0xdb, 0x5c, 0xdb, 0x5c, 0x2d, 0x92, 0x5c, 0x10, 0x02, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xb6, 0x1a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x58, 0xff, 0x00, 0x00, 0x21,
    0x00, 0x5b, 0x21, 0x17, 0x00, 0x40, 0xe0, 0x50, 0x21, 0x18, 0x21, 0x17, 0x01, 0x38, 0x00, 0x38,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xf4, 0x09, 0xa8, 0x10, 0x4b, 0xf4, 0x09, 0xc4, 0x15, 0x53,
    0x81, 0x0f, 0xc4, 0x15, 0x52, 0xf4, 0x09, 0xc4, 0x15, 0x50, 0x80, 0x80, 0xf9, 0xc0, 0x33, 0x32,
    0x37, 0x36, 0x38, 0x0e, 0x00, 0x00, 0x00, 0x80, 0x00, 0x0d, 0x80, 0x00, 0x00, 0x00, 0x80, 0x00,
    0x00, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

/* The machine stack under RAMTOP there, from SP up: the return to STACK-BC (2D2Bh, where
 * the program's RET goes on with the line), the calculator's and the statement loop's
 * returns, the error return (1303h, where ERR_SP points) and the GO SUB stack's end
 * marker (3E00h). */
static const uint8_t ZX_STACK[24] = {
    0x2b, 0x2d, 0x65, 0x33, 0x00, 0x00, 0xed, 0x10, 0x0d, 0x00, 0x09, 0x00,
    0x85, 0x1c, 0x10, 0x1c, 0x52, 0x1b, 0x76, 0x1b, 0x03, 0x13, 0x00, 0x3e
};
#define ZX_STACK_ERR_SP 20u   /* the error return's offset in ZX_STACK */

/* The user graphics A to U, FF58h on: the ROM's own letters A to U (its character set
 * from 3E08h), which it copies there when it starts. */
static const uint8_t ZX_UDG_DATA[168] = {
    0x00, 0x3c, 0x42, 0x42, 0x7e, 0x42, 0x42, 0x00, 0x00, 0x7c, 0x42, 0x7c, 0x42, 0x42, 0x7c, 0x00,
    0x00, 0x3c, 0x42, 0x40, 0x40, 0x42, 0x3c, 0x00, 0x00, 0x78, 0x44, 0x42, 0x42, 0x44, 0x78, 0x00,
    0x00, 0x7e, 0x40, 0x7c, 0x40, 0x40, 0x7e, 0x00, 0x00, 0x7e, 0x40, 0x7c, 0x40, 0x40, 0x40, 0x00,
    0x00, 0x3c, 0x42, 0x40, 0x4e, 0x42, 0x3c, 0x00, 0x00, 0x42, 0x42, 0x7e, 0x42, 0x42, 0x42, 0x00,
    0x00, 0x3e, 0x08, 0x08, 0x08, 0x08, 0x3e, 0x00, 0x00, 0x02, 0x02, 0x02, 0x42, 0x42, 0x3c, 0x00,
    0x00, 0x44, 0x48, 0x70, 0x48, 0x44, 0x42, 0x00, 0x00, 0x40, 0x40, 0x40, 0x40, 0x40, 0x7e, 0x00,
    0x00, 0x42, 0x66, 0x5a, 0x42, 0x42, 0x42, 0x00, 0x00, 0x42, 0x62, 0x52, 0x4a, 0x46, 0x42, 0x00,
    0x00, 0x3c, 0x42, 0x42, 0x42, 0x42, 0x3c, 0x00, 0x00, 0x7c, 0x42, 0x42, 0x7c, 0x40, 0x40, 0x00,
    0x00, 0x3c, 0x42, 0x42, 0x52, 0x4a, 0x3c, 0x00, 0x00, 0x7c, 0x42, 0x42, 0x7c, 0x44, 0x42, 0x00,
    0x00, 0x3c, 0x40, 0x3c, 0x02, 0x42, 0x3c, 0x00, 0x00, 0xfe, 0x10, 0x10, 0x10, 0x10, 0x10, 0x00,
    0x00, 0x42, 0x42, 0x42, 0x42, 0x42, 0x3c, 0x00
};

/* ---- Where bytes go -------------------------------------------------------------------------- */

/* The devices with banks: the 128K's at C000h (5 and 2 also the memory at 4000h and 8000h), the
 * 6128's extra 4-7 at 4000h (1 its own memory there), the Sega mapper's slot 2 at 8000h (a
 * cartridge's 16 KB banks; 0 and 1 the ROM at 0000h and 4000h, which slots 0 and 1 keep); the
 * SNES's LoROM banks of 32 KB at 8000h of banks 01h-3Fh (bank 00h's the 64K's); a Game Boy MBC5
 * cartridge's at 4000h (0 the ROM at 0000h). */
static const Z51AsmBanked BANKED[] = {
    { "zxspectrum128", 128, 0xC000, 0x4000, 3, 0, 7, 0, { { 5, 0x4000 }, { 2, 0x8000 } },
      "the 128K has banks 0 to 7" },
    { "amstradcpc6128", Z51_ASM_CPC6128, 0x4000, 0x4000, 1, 4, 7, 1, { { 1, 0x4000 }, { -1, 0 } },
      "at 4000h the 6128 has its bank 1 or the extra 4 to 7" },
    { "segamapper", Z51_ASM_SEGA, 0x8000, 0x4000, 2, 0, Z51_BANK_COUNT - 1, 2,
      { { 0, 0x0000 }, { 1, 0x4000 } }, "the Sega mapper has banks 0 to 63 here" },
    { "msxascii16", Z51_ASM_ASCII16, 0x4000, 0x4000, 1, 2, Z51_BANK_COUNT - 1, 0,
      { { 0, 0x4000 }, { -1, 0 } }, "at 4000h the MegaROM has its bank 0 or 2 to 63" },
    { "msxmapper", Z51_ASM_MAPPER, 0x4000, 0x4000, 1, 4, 7, 2, { { 2, 0x4000 }, { -1, 0 } },
      "at 4000h the MSX2 has its segment 2 or 4 to 7" },
    { "nesbanks", Z51_ASM_NES, 0x8000, 0x4000, 2, 0, 30, 0, { { -1, 0 }, { -1, 0 } },
      "at 8000h the NES's cartridge has banks 0 to 30" },
    { "sneslorom", Z51_ASM_SNES, 0x8000, 0x8000, 0, 1, 63, 0, { { 0, 0x8000 }, { -1, 0 } },
      "at 8000h the SNES's LoROM cartridge has banks 0 to 63" },
    { "gbmbc5", Z51_ASM_MBC5, 0x4000, 0x4000, 1, 1, Z51_BANK_COUNT - 1, 1,
      { { 0, 0x0000 }, { -1, 0 } }, "at 4000h the MBC5 cartridge has banks 1 to 63" },
};

const Z51AsmBanked *z51_asm_banked(int device)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(BANKED); i++) {
        if (BANKED[i].id == device) {
            return &BANKED[i];
        }
    }
    return NULL;
}

const Z51AsmBanked *z51_asm_banked_named(const char *word, size_t length)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(BANKED); i++) {
        if (z51_asm_same_word(word, length, BANKED[i].name)) {
            return &BANKED[i];
        }
    }
    return NULL;
}

int32_t z51_asm_same(const Z51AsmBanked *d, int bank)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(d->same); i++) {
        if (d->same[i].bank == bank) {
            return d->same[i].at;
        }
    }
    return -1;
}

bool z51_asm_page_ok(const Z51AsmBanked *d, int bank)
{
    return z51_asm_same(d, bank) >= 0 || (bank >= d->first && bank <= d->last);
}

/* Bank `bank`'s bytes, its used bits after them: made zeros when first written. */
static uint8_t *bank_memory(Z51Asm *a, int bank)
{
    if (!a->banks[bank]) {
        a->banks[bank] = (uint8_t *)core_alloc_zero(Z51_ASM_BANK_MAX + Z51_ASM_BANK_MAX / 8u);
    }
    return a->banks[bank];
}

/* In the window of a device with banks, the bank shown there (or the 64K where it is the 64K's
 * memory); elsewhere the 64K. */
uint8_t *z51_asm_cell(Z51Asm *a, uint32_t address, uint8_t **used, int *bit)
{
    const Z51AsmBanked *d = z51_asm_banked(a->device);
    address &= 0xFFFFu;
    if (d && address >= d->window && address < (uint32_t)d->window + d->size) {
        int32_t same = z51_asm_same(d, a->bank);
        uint32_t offset = address - d->window;
        if (same < 0) {
            uint8_t *bank = bank_memory(a, a->bank);
            *bit = (int)(offset & 7u);
            *used = bank + Z51_ASM_BANK_MAX + (offset >> 3);
            return bank + offset;
        }
        address = (uint32_t)same + offset;
    }
    *bit = (int)(address & 7u);
    *used = &a->used[address >> 3];
    return &a->memory[address];
}

/* The bank a byte at `address` is in: the one in the window (none when that is the memory
 * always there, the 6128's 1), or one that is the 64K's memory there; -1 none. */
int z51_asm_line_bank(const Z51Asm *a, uint32_t address)
{
    const Z51AsmBanked *d = z51_asm_banked(a->device);
    if (!d) {
        return -1;
    }
    if (address >= d->window && address < (uint32_t)d->window + d->size) {
        return z51_asm_same(d, a->bank) == d->window ? -1 : a->bank;
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(d->same); i++) {
        if (d->same[i].bank >= 0 && d->same[i].at != d->window && address >= d->same[i].at &&
            address < (uint32_t)d->same[i].at + d->size) {
            return d->same[i].bank;
        }
    }
    return -1;
}

void z51_asm_emit(Z51Asm *a, int value)
{
    if (a->pc > 0xFFFFu) {
        if (!a->pc_wrapped) {
            Z51_ASM_ERROR(a, "past the end of memory (FFFFh)");
        }
        a->pc_wrapped = true;
        a->pc++;
        return;
    }
    if (a->final) {
        uint8_t *used;
        int bit;
        *z51_asm_cell(a, a->pc, &used, &bit) = (uint8_t)value;
        *used = (uint8_t)(*used | (1u << bit));
    }
    a->pc++;
    a->line_bytes++;
}

void z51_asm_emit_byte(Z51Asm *a, int32_t value, bool unknown)
{
    if (!unknown && (value < -128 || value > 255)) {
        Z51_ASM_FINAL_ERROR(a, "value %d does not fit in a byte", (int)value);
    }
    z51_asm_emit(a, value & 255);
}

void z51_asm_emit_word(Z51Asm *a, int32_t value, bool unknown)
{
    if (!unknown && (value < -32768 || value > 65535)) {
        Z51_ASM_FINAL_ERROR(a, "value %d does not fit in a word", (int)value);
    }
    z51_asm_emit(a, value & 255);
    z51_asm_emit(a, (value >> 8) & 255);
}

/* ---- The Spectrum after BASIC ---------------------------------------------------------------- */

/* Not marked as used: only the program counts for z51_asm_range. */
void z51_asm_zx_init_memory(Z51Asm *a)
{
    uint16_t sp = (uint16_t)(a->ramtop + 1u - sizeof ZX_STACK);
    uint16_t err_sp = (uint16_t)(sp + ZX_STACK_ERR_SP);
    memset(a->memory + 0x5800, 0x38, 0x300);                     /* INK 0, PAPER 7 */
    memcpy(a->memory + ZX_UDG, ZX_UDG_DATA, sizeof ZX_UDG_DATA);
    if (a->device == 128) {
        memcpy(bank_memory(a, 0) + (ZX_UDG - 0xC000u), ZX_UDG_DATA, sizeof ZX_UDG_DATA);
    }
    memcpy(a->memory + ZX_SYSVARS, ZX_SYSVARS_DATA, sizeof ZX_SYSVARS_DATA);
    a->memory[ZX_SYSVARS + 0xB2] = (uint8_t)a->ramtop;           /* RAMTOP */
    a->memory[ZX_SYSVARS + 0xB3] = (uint8_t)(a->ramtop >> 8);
    a->memory[ZX_SYSVARS + 0x3D] = (uint8_t)err_sp;              /* ERR_SP */
    a->memory[ZX_SYSVARS + 0x3E] = (uint8_t)(err_sp >> 8);
    memcpy(a->memory + sp, ZX_STACK, sizeof ZX_STACK);
}

/* The BASIC stack still there, with two free bytes under it for the start. */
bool z51_asm_zx_stack_intact(const Z51Asm *a, uint16_t *sp)
{
    uint16_t ramtop = a->ramtop ? a->ramtop : (uint16_t)Z51_ASM_RAMTOP;
    *sp = (uint16_t)(ramtop + 1u - sizeof ZX_STACK);
    return !a->memory[*sp - 2] && !a->memory[*sp - 1] &&
           memcmp(a->memory + *sp, ZX_STACK, sizeof ZX_STACK) == 0;
}

/* The registers as the ROM leaves them where USR enters the program (as the
 * system variables): BC = start, IY = 5C3Ah, HL' for the calculator, IM 1,
 * interrupts on. */
static void usr_registers(uint16_t start, uint16_t sp, FmtZxSnaRegs *r)
{
    memset(r, 0, sizeof *r);
    r->i = 0x3F;
    r->hl2 = 0x2758;
    r->de2 = 0x369B;
    r->bc2 = 0x1721;
    r->af2 = 0x0044;
    r->hl = 0x2D2B;
    r->de = 0x5CDB;
    r->bc = start;
    r->iy = 0x5C3A;
    r->ix = 0x03D4;
    r->iff2 = true;
    r->r = 0;
    r->af = 0x0054;
    r->sp = sp;
    r->im = 1;
    r->border = 7;
}

void z51_asm_make_sna48(const Z51Asm *a, uint16_t start, uint8_t *out)
{
    FmtZxSnaRegs r;
    uint16_t sp;
    /* the start pushed under the BASIC stack, so that its RET goes back to
     * BASIC; without that stack, at 4000h (the first pixels) */
    if (z51_asm_zx_stack_intact(a, &sp)) {
        sp = (uint16_t)(sp - 2u);
    } else {
        sp = 0x4000;
    }
    usr_registers(start, sp, &r);
    fmt_zx_sna_write_header(&r, out);
    memcpy(out + FMT_ZX_SNA_HEADER, a->memory + 0x4000, 3u * FMT_ZX_BANK_SIZE);
    out[FMT_ZX_SNA_HEADER + sp - 0x4000u] = (uint8_t)start;
    out[FMT_ZX_SNA_HEADER + sp + 1u - 0x4000u] = (uint8_t)(start >> 8);
}

size_t z51_asm_make_sna128(const Z51Asm *a, uint16_t start, int bank, uint8_t *out)
{
    const uint8_t *banks[8];
    FmtZxSnaRegs r;
    int i;
    uint16_t sp = (uint16_t)((a->ramtop ? a->ramtop : (uint16_t)Z51_ASM_RAMTOP) + 1u -
                             sizeof ZX_STACK);
    for (i = 0; i < 8; i++) {
        banks[i] = z51_asm_bank(a, i);
    }
    usr_registers(start, sp, &r);           /* PC is in the file: nothing pushed */
    return fmt_zx_sna128_write(&r, start, (uint8_t)(0x10 | bank), banks, out);
}

/* ---- Outputs --------------------------------------------------------------------------------- */

uint8_t *z51_asm_output_bytes(const Z51Asm *a, size_t i, size_t *size)
{
    const Z51AsmOutput *o = z51_asm_output_at(a, i);
    uint8_t *data;
    if (!o) {
        *size = 0;
        return NULL;
    }
    if (o->kind == Z51_ASM_OUTPUT_BIN) {
        *size = o->length;
        data = (uint8_t *)core_alloc(o->length ? o->length : 1u);
        memcpy(data, a->memory + o->start, o->length);
        return data;
    }
    if (o->device == 128) {
        data = (uint8_t *)core_alloc(FMT_ZX_SNA128_MAX);
        *size = z51_asm_make_sna128(a, o->start, o->bank, data);
        return data;
    }
    data = (uint8_t *)core_alloc(FMT_ZX_SNA48_SIZE);
    z51_asm_make_sna48(a, o->start, data);
    *size = FMT_ZX_SNA48_SIZE;
    return data;
}
