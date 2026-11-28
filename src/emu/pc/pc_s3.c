/*
 * emu/pc/pc_s3.c - The S3 Trio64's extensions to the VGA (07 §5, D-058
 * step 3).
 *
 * Locks: CR2Dh-CR3Fh need CR38h = 48h, CR40h and on need CR39h = A5h (or
 * A0h), SR09h and on need SR08h = 06h; locked registers are neither
 * written nor read (FFh). Identification, read-only: CR2Dh/CR2Eh the
 * device (8811h, the Trio64), CR2Fh its revision, CR30h the chip (E1h),
 * CR36h the configuration (4 MB). What the registers do here:
 *   CR31h  bit 0 the CPU's bank on, bit 3 the enhanced mapping (all
 *          memory linear through chain-4 and the display), bits 4-5 the
 *          start address's bits 16-17
 *   CR35h  bits 0-3 the bank (with CR51h bits 2-3 above them)
 *   CR3Ah  bit 4 the enhanced 8-bit pixels
 *   CR43h  bit 2 the line offset's bit 8 (when CR51h gives none)
 *   CR51h  bits 0-1 the start address's bits 18-19, 2-3 the bank's bits
 *          4-5, 4-5 the line offset's bits 8-9
 *   CR58h  bit 4 the linear frame buffer on, bits 0-1 its window (64 KB,
 *          1, 2 or 4 MB); CR59h/CR5Ah its address's bits 31-24 and 23-16
 *   CR5Dh  the horizontal total's and display end's bit 8 (bits 0, 1)
 *   CR5Eh  bit 10 of the vertical total (0), display end (1), blank (2),
 *          retrace (4) and line compare (6)
 *   CR67h  bits 4-7 the pixel format: 0 VGA or 8 bits, 3 15 bits, 5 16
 *          bits, 13 32 bits
 *   CR69h  bits 0-4 the start address's bits 16-20 (over CR31h/CR51h)
 *   CR6Ah  bits 0-6 the bank (over CR35h/CR51h)
 *   SR12h/SR13h  the clock synthesizer: 14.31818 MHz x (M + 2) / ((N + 2)
 *          x 2^R), N and R from SR12h's bits 0-4 and 5-6, M from SR13h's
 *          bits 0-6; misc register clock selects 2 and 3 take it.
 *
 * Not modelled: the graphics engine (BitBLT, lines, the 8514/A ports), the
 * hardware cursor, the streams processor, the 8-bit DAC, interlace, the
 * memory-mapped I/O; horizontal timings count 8 pixels a character in
 * every depth (the Trio64 doubles them for 15 and 16-bit pixels).
 */
#include "emu/pc/pc_vga.h"

#define S3_XTAL 14318180u

/* The synthesizer's frequency from SR12h and SR13h. */
static void set_clock(PcVga *v)
{
    unsigned n = v->seq[0x12] & 0x1F, r = (v->seq[0x12] >> 5) & 3, m = v->seq[0x13] & 0x7F;
    uint64_t num = (uint64_t)S3_XTAL * (m + 2u), den = (uint64_t)(n + 2u) << r;
    emu_clock_init(&v->dot_clock[2], num, den, v->master_hz);
    emu_clock_init(&v->dot_clock[3], num, den, v->master_hz);
}

static void update_lfb(PcVga *v)
{
    static const uint32_t WINDOW[4] = { 0x10000, 0x100000, 0x200000, 0x400000 };
    uint32_t size = WINDOW[v->crtc[0x58] & 3];
    uint32_t base = ((uint32_t)v->crtc[0x59] << 24 | (uint32_t)v->crtc[0x5A] << 16) & ~(size - 1);
    bool on = (v->crtc[0x58] & 0x10) != 0;
    if (size > v->vram_size) {
        size = v->vram_size;
    }
    if (on == v->lfb_on && base == v->lfb_base && size == v->lfb_size) {
        return;
    }
    v->lfb_on = on;
    v->lfb_base = base;
    v->lfb_size = size;
    if (v->lfb_listener != NULL) {
        v->lfb_listener(v->lfb_user);
    }
}

void pc_s3_reset(PcVga *v)
{
    v->bank = 0;
    if (v->model == PC_VGA_MODEL_S3) {
        v->seq[0x12] = 0x49;   /* N 9, R 2, M 75: 14.318 MHz x 77 / 44, about 25.06 MHz */
        v->seq[0x13] = 0x4B;
        set_clock(v);
    }
    update_lfb(v);
}

bool pc_s3_crtc_open(const PcVga *v, unsigned index)
{
    if (v->model != PC_VGA_MODEL_S3 || index < 0x2D || index == 0x38 || index == 0x39) {
        return true;
    }
    if (index < 0x40) {
        return v->crtc[0x38] == 0x48;
    }
    return v->crtc[0x39] == 0xA5 || v->crtc[0x39] == 0xA0;
}

bool pc_s3_seq_open(const PcVga *v, unsigned index)
{
    return v->model != PC_VGA_MODEL_S3 || index <= 8 || v->seq[8] == 0x06;
}

uint8_t pc_s3_crtc_read(const PcVga *v, unsigned index)
{
    static const struct { uint8_t index, value; } IDS[] = {
        { 0x2D, 0x88 }, { 0x2E, 0x11 }, { 0x2F, 0x00 }, { 0x30, 0xE1 },
        { 0x36, 0x0E },   /* 4 MB, fast page mode, PCI */
    };
    size_t i;
    if (v->model == PC_VGA_MODEL_S3) {
        for (i = 0; i < CORE_ARRAY_COUNT(IDS); i++) {
            if (IDS[i].index == index) {
                return IDS[i].value;
            }
        }
    }
    return v->crtc[index];
}

void pc_s3_crtc_written(PcVga *v, unsigned index)
{
    switch (index) {
    case 0x31:
        v->plane_mask = (v->crtc[0x31] & 0x08) ? v->vram_size / 4 - 1 : PC_VGA_PLANE_SIZE - 1;
        break;
    case 0x35: case 0x51:
        v->bank = (v->crtc[0x35] & 0x0Fu) | ((v->crtc[0x51] >> 2) & 3u) << 4;
        break;
    case 0x6A:
        v->bank = v->crtc[0x6A] & 0x7Fu;
        break;
    case 0x58: case 0x59: case 0x5A:
        update_lfb(v);
        break;
    default:
        break;
    }
}

void pc_s3_seq_written(PcVga *v, unsigned index)
{
    if (index == 0x12 || index == 0x13) {
        set_clock(v);
    }
}
