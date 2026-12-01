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

/* On DEVICE ZXSPECTRUM128, C000h on is the bank in slot 3 (banks 5 and 2
 * are also the memory at 4000h and 8000h). */
uint8_t *z51_asm_cell(Z51Asm *a, uint32_t address, uint8_t **used, int *bit)
{
    if (a->device == Z51_ASM_CPC6128 && a->bank >= 4 && (address & 0xFFFFu) >= 0x4000u &&
        (address & 0xFFFFu) < 0x8000u) {   /* the 6128's extra bank at 4000h */
        uint32_t offset = (address & 0xFFFFu) - 0x4000u;
        *bit = (int)(offset & 7u);
        *used = &a->banks_used[a->bank][offset >> 3];
        return &a->banks[a->bank][offset];
    }
    bool banked = a->device == 128 && (address & 0xFFFFu) >= 0xC000u;
    address &= 0xFFFFu;
    if (banked && a->bank != 5 && a->bank != 2) {
        uint32_t offset = address - 0xC000u;
        *bit = (int)(offset & 7u);
        *used = &a->banks_used[a->bank][offset >> 3];
        return &a->banks[a->bank][offset];
    }
    if (banked) {
        address = (a->bank == 5 ? 0x4000u : 0x8000u) + (address - 0xC000u);
    }
    *bit = (int)(address & 7u);
    *used = &a->used[address >> 3];
    return &a->memory[address];
}

int z51_asm_line_bank(const Z51Asm *a, uint32_t address)
{
    if (a->device == Z51_ASM_CPC6128) {
        return a->bank >= 4 && address >= 0x4000u && address < 0x8000u ? a->bank : -1;
    }
    if (a->device != 128) {
        return -1;
    }
    return address >= 0xC000u ? a->bank : address >= 0x8000u ? 2 : address >= 0x4000u ? 5 : -1;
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
        memcpy(a->banks[0] + (ZX_UDG - 0xC000u), ZX_UDG_DATA, sizeof ZX_UDG_DATA);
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
