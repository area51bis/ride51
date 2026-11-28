/*
 * emu/pc/pc_vga.c - VGA registers and memory.
 */
#include "emu/pc/pc_vga.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <limits.h>
#include <string.h>

/* Status 1 bits. */
enum { ST_NO_DISPLAY = 0x01, ST_RETRACE = 0x08 };

static bool color(const PcVga *v)
{
    return (v->misc & 0x01) != 0;   /* CRTC and status at 3Dxh, else 3Bxh */
}

/* The window graphics register 6 selects. */
static void update_window(PcVga *v)
{
    static const uint32_t BASE[4] = { 0xA0000, 0xA0000, 0xB0000, 0xB8000 };
    static const uint32_t SIZE[4] = { 0x20000, 0x10000, 0x8000, 0x8000 };
    unsigned map = (v->gc[6] >> 2) & 3;
    v->window_base = BASE[map];
    v->window_size = SIZE[map];
}

void pc_vga_set_model(PcVga *v, PcVgaModel model)
{
    /* the dot clocks in Hz, as fractions */
    static const uint64_t CLOCKS[][2][2] = {
        { { 14318180, 1 }, { 16257000, 1 } },   /* EGA */
        { { 25175000, 1 }, { 28322000, 1 } },   /* VGA */
        { { 25175000, 1 }, { 28322000, 1 } },   /* S3: its synthesizer is pc_s3.c's */
    };
    static const struct { uint8_t seq, crtc; uint32_t vram; } SIZES[] = {
        { 5, 0x19, PC_VGA_VRAM_SIZE }, { 5, 0x19, PC_VGA_VRAM_SIZE },
        { 0x19, 0x70, PC_S3_VRAM_SIZE },
    };
    unsigned i;
    v->model = model;
    for (i = 0; i < 4; i++) {
        emu_clock_init(&v->dot_clock[i], CLOCKS[model][i & 1][0], CLOCKS[model][i & 1][1],
                       v->master_hz);
    }
    v->seq_count = SIZES[model].seq;
    v->crtc_count = SIZES[model].crtc;
    v->vram_size = SIZES[model].vram;
    v->changes++;
}

void pc_vga_init(PcVga *v, EmuSched *sched, uint64_t master_hz)
{
    unsigned i;
    memset(v, 0, sizeof(*v));
    v->vram = (uint8_t *)core_alloc_zero(PC_S3_VRAM_SIZE);   /* the largest model's */
    v->sched = sched;
    v->master_hz = master_hz;
    for (i = 0; i < 256; i++) {
        unsigned bit;
        for (bit = 0; bit < 8; bit++) {
            v->spread[i] |= ((i >> bit) & 1u) << (bit * 4);
        }
    }
    v->rgb15 = (uint32_t *)core_alloc(65536u * sizeof(uint32_t));
    v->rgb16 = (uint32_t *)core_alloc(65536u * sizeof(uint32_t));
    for (i = 0; i < 65536u; i++) {
        unsigned r = (i >> 10) & 31, g = (i >> 5) & 31, b = i & 31, g6 = (i >> 5) & 63;
        unsigned r16 = (i >> 11) & 31;
        v->rgb15[i] = (uint32_t)((r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 |
                                 (b << 3 | b >> 2));
        v->rgb16[i] = (uint32_t)((r16 << 3 | r16 >> 2) << 16 | (g6 << 2 | g6 >> 4) << 8 |
                                 (b << 3 | b >> 2));
    }
    pc_vga_set_model(v, PC_VGA_MODEL_VGA);
    pc_vga_reset(v);
}

void pc_vga_fini(PcVga *v)
{
    core_free(v->vram);
    core_free(v->rgb15);
    core_free(v->rgb16);
    pc_raster_fini(&v->raster);
    v->vram = NULL;
    v->rgb15 = v->rgb16 = NULL;
}

void pc_vga_set_lfb_listener(PcVga *v, PcVgaLfbListener listener, void *user)
{
    v->lfb_listener = listener;
    v->lfb_user = user;
}

void pc_vga_clear(PcVga *v, uint32_t bytes)
{
    memset(v->vram, 0, bytes < v->vram_size ? bytes : v->vram_size);
    v->changes++;
}

void pc_vga_reset(PcVga *v)
{
    v->misc = 0x01;
    memset(v->seq, 0, sizeof(v->seq));
    memset(v->crtc, 0, sizeof(v->crtc));
    memset(v->gc, 0, sizeof(v->gc));
    memset(v->attr, 0, sizeof(v->attr));
    memset(v->latch, 0, sizeof(v->latch));
    v->gc[6] = 0x0C;   /* B8000h, text: the window a VGA BIOS leaves for mode 3 */
    v->seq_index = v->crtc_index = v->gc_index = v->attr_index = 0;
    v->attr_data_next = false;
    v->pel_mask = 0xFF;
    v->dac_write = v->dac_read = 0;
    v->dac_reading = false;
    v->feature = 0;
    v->plane_mask = PC_VGA_PLANE_SIZE - 1;
    v->changes++;
    pc_s3_reset(v);
    update_window(v);
}

/* ---- Timing ------------------------------------------------------------- */


/* Display enable and vertical retrace now, from the CRTC timings. */
static uint8_t status1(const PcVga *v)
{
    unsigned char_width = (v->seq[1] & 0x01) ? 8 : 9;
    unsigned halve = (v->seq[1] & 0x08) ? 2 : 1;
    unsigned dots_per_line = pc_vga_line_dots(v);
    unsigned display_dots = pc_vga_display_chars(v) * char_width * halve;
    unsigned lines = pc_vga_total_lines(v);
    unsigned display_lines = pc_vga_display_lines(v);
    unsigned retrace = pc_vga_crtc_bits(v, 0x10, 2, 7, 4);
    unsigned retrace_lines = (v->crtc[0x11] - retrace) & 15;
    uint64_t frame = (uint64_t)dots_per_line * lines;
    uint64_t at = pc_vga_dots(v) % frame;
    unsigned line = (unsigned)(at / dots_per_line);
    unsigned dot = (unsigned)(at % dots_per_line);
    uint8_t status = 0;
    if (line >= display_lines || dot >= display_dots) {
        status |= ST_NO_DISPLAY;
    }
    if (retrace_lines == 0) {
        retrace_lines = 16;   /* the end register counts modulo 16 */
    }
    if (line >= retrace && line < retrace + retrace_lines) {
        status |= ST_RETRACE;
    }
    return status;
}

/* ---- Ports -------------------------------------------------------------- */

/* What the EGA lacks of the VGA's registers: bits its registers do not
 * have (overflow and maximum scan line bits 5-7, doubleword mode, chain-4,
 * the 256-colour shift, the attribute mode's VGA bits). */
static uint8_t ega_value(const PcVga *v, uint8_t group, unsigned index, uint8_t value)
{
    static const struct { uint8_t group, index, keep; } MASKS[] = {
        { 'C', 0x07, 0x1F }, { 'C', 0x09, 0x1F }, { 'C', 0x14, 0x1F }, { 'S', 0x04, 0x07 },
        { 'G', 0x05, 0x3B }, { 'A', 0x10, 0x0F }, { 'A', 0x14, 0x00 },
    };
    size_t i;
    if (v->model != PC_VGA_MODEL_EGA) {
        return value;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(MASKS); i++) {
        if (MASKS[i].group == group && MASKS[i].index == index) {
            return (uint8_t)(value & MASKS[i].keep);
        }
    }
    return value;
}

static void write_crtc(PcVga *v, uint8_t value)
{
    unsigned i = v->crtc_index;
    if (i >= v->crtc_count || !pc_s3_crtc_open(v, i)) {
        return;
    }
    value = ega_value(v, 'C', i, value);
    if ((v->crtc[0x11] & 0x80) && i <= 7) {
        /* Registers 0-7 are protected; only the line compare bit of 7 is not. */
        if (i == 7) {
            v->crtc[7] = (uint8_t)((v->crtc[7] & ~0x10) | (value & 0x10));
        }
        return;
    }
    v->crtc[i] = value;
    if (v->model == PC_VGA_MODEL_S3) {
        pc_s3_crtc_written(v, i);
    }
}

static void write_attr(PcVga *v, uint8_t value)
{
    if (!v->attr_data_next) {
        v->attr_index = value & 0x3F;   /* bit 5: the palette is shown */
    } else if ((v->attr_index & 0x1F) < sizeof(v->attr)) {
        v->attr[v->attr_index & 0x1F] = ega_value(v, 'A', v->attr_index & 0x1F, value);
    }
    v->attr_data_next = !v->attr_data_next;
}

/* Whether a write to `port` may change what is shown (then the lines the
 * beam has passed are drawn first): data of the registers the picture is
 * made from, not indexes nor what only the CPU's accesses use. */
static bool shown(const PcVga *v, uint16_t port, bool crtc_port)
{
    enum { SEQ_SHOWN = 1u << 1 | 1u << 3, GC_SHOWN = 1u << 5 | 1u << 6 };
    switch (port) {
    case 0x3C0: return v->attr_data_next;
    case 0x3C2: case 0x3C6: case 0x3C9: return true;
    case 0x3C5: return v->seq_index < 8 && ((SEQ_SHOWN >> v->seq_index) & 1);
    case 0x3CF: return v->gc_index < 8 && ((GC_SHOWN >> v->gc_index) & 1);
    case 0x3B5: case 0x3D5: return crtc_port;
    default: return false;
    }
}

static void write_dac(PcVga *v, uint16_t port, uint8_t value)
{
    switch (port) {
    case 0x3C6: v->pel_mask = value; break;
    case 0x3C7: v->dac_read = (unsigned)value * 3; v->dac_reading = true; break;
    case 0x3C8: v->dac_write = (unsigned)value * 3; v->dac_reading = false; break;
    default:
        v->dac[v->dac_write] = value & 0x3F;
        v->dac_write = (v->dac_write + 1) % sizeof(v->dac);
        break;
    }
}

void pc_vga_write(PcVga *v, uint16_t port, uint8_t value)
{
    bool crtc_port = color(v) ? (port & 0xFFF0) == 0x3D0 : (port & 0xFFF0) == 0x3B0;
    if (shown(v, port, crtc_port)) {
        pc_vga_catch_up(v);
        v->changes++;
    }
    if ((port == 0x3B4 || port == 0x3D4) && crtc_port) {
        v->crtc_index = value;
        return;
    }
    if ((port == 0x3B5 || port == 0x3D5) && crtc_port) {
        write_crtc(v, value);
        return;
    }
    if ((port == 0x3BA || port == 0x3DA) && crtc_port) {
        v->feature = value;
        return;
    }
    switch (port) {
    case 0x3C0: write_attr(v, value); break;
    case 0x3C2: v->misc = value; break;
    case 0x3C4: v->seq_index = value; break;
    case 0x3CE: v->gc_index = value; break;
    case 0x3CF:
        if (v->gc_index < sizeof(v->gc)) {
            v->gc[v->gc_index] = ega_value(v, 'G', v->gc_index, value);
            update_window(v);
        }
        break;
    case 0x3C5:
        if (v->seq_index < v->seq_count && pc_s3_seq_open(v, v->seq_index)) {
            v->seq[v->seq_index] = ega_value(v, 'S', v->seq_index, value);
            if (v->model == PC_VGA_MODEL_S3) {
                pc_s3_seq_written(v, v->seq_index);
            }
        }
        break;
    case 0x3C6: case 0x3C7: case 0x3C8: case 0x3C9:
        if (v->model != PC_VGA_MODEL_EGA) {   /* the EGA has no DAC */
            write_dac(v, port, value);
        }
        break;
    default: break;
    }
}

/* Whether the EGA lets `port` be read: input status 0 and 1 and the
 * CRTC's start address, cursor and light pen registers; the rest of its
 * registers are write-only (FFh). */
static bool ega_readable(const PcVga *v, uint16_t port, bool crtc_port)
{
    if (port == 0x3C2 || ((port == 0x3BA || port == 0x3DA) && crtc_port)) {
        return true;
    }
    return (port == 0x3B5 || port == 0x3D5) && crtc_port && v->crtc_index >= 0x0C &&
           v->crtc_index <= 0x11;
}

uint8_t pc_vga_read(PcVga *v, uint16_t port, bool take)
{
    bool crtc_port = color(v) ? (port & 0xFFF0) == 0x3D0 : (port & 0xFFF0) == 0x3B0;
    uint8_t value;
    if (v->model == PC_VGA_MODEL_EGA && !ega_readable(v, port, crtc_port)) {
        return 0xFF;
    }
    if ((port == 0x3B4 || port == 0x3D4) && crtc_port) {
        return v->crtc_index;
    }
    if ((port == 0x3B5 || port == 0x3D5) && crtc_port) {
        return v->crtc_index < v->crtc_count && pc_s3_crtc_open(v, v->crtc_index)
                   ? pc_s3_crtc_read(v, v->crtc_index) : 0xFF;
    }
    if ((port == 0x3BA || port == 0x3DA) && crtc_port) {
        if (take) {
            v->attr_data_next = false;   /* reading status 1 resets the flip-flop */
        }
        return status1(v);
    }
    switch (port) {
    case 0x3C0: return v->attr_index;
    case 0x3C1: return (v->attr_index & 0x1F) < sizeof(v->attr) ? v->attr[v->attr_index & 0x1F] : 0;
    case 0x3C2: return 0x10;   /* input status 0: switch sense (colour monitor) */
    case 0x3C4: return v->seq_index;
    case 0x3C5:
        return v->seq_index < v->seq_count && pc_s3_seq_open(v, v->seq_index)
                   ? v->seq[v->seq_index] : 0xFF;
    case 0x3C6: return v->pel_mask;
    case 0x3C7: return v->dac_reading ? 0x03 : 0x00;
    case 0x3C8: return (uint8_t)(v->dac_write / 3);
    case 0x3C9:
        value = v->dac[v->dac_read];
        if (take) {
            v->dac_read = (v->dac_read + 1) % sizeof(v->dac);
        }
        return value;
    case 0x3CA: return v->feature;
    case 0x3CC: return v->misc;
    case 0x3CE: return v->gc_index;
    case 0x3CF: return v->gc_index < sizeof(v->gc) ? v->gc[v->gc_index] : 0xFF;
    default:    return 0xFF;
    }
}

/* ---- Memory -------------------------------------------------------------- */

/* Where a CPU offset in the window goes: the offset in the planes, the
 * planes a write reaches, and the plane read mode 0 gives. On the S3 the
 * bank adds 64 KB units, and in its enhanced mapping chain-4 addresses
 * all memory linearly (byte L is plane L & 3 at offset L / 4). */
static void locate(const PcVga *v, uint32_t offset, uint32_t *at, unsigned *write_planes,
                   unsigned *read_plane)
{
    unsigned map_mask = v->seq[2] & 0x0F;
    if (v->model == PC_VGA_MODEL_S3 && (v->crtc[0x31] & 0x01)) {
        offset += v->bank << 16;
    }
    if ((v->seq[4] & 0x08) && pc_s3_enhanced(v)) {
        *at = offset >> 2;
        *write_planes = map_mask & (1u << (offset & 3));
        *read_plane = offset & 3;
    } else if (v->seq[4] & 0x08) {       /* chain-4: the low bits choose the plane */
        *at = offset & ~3u;
        *write_planes = map_mask & (1u << (offset & 3));
        *read_plane = offset & 3;
    } else if (!(v->seq[4] & 0x04)) {    /* odd/even: even to planes 0, 2; odd to 1, 3 */
        *at = offset & ~1u;
        *write_planes = map_mask & ((offset & 1) ? 0x0Au : 0x05u);
        *read_plane = (v->gc[5] & 0x10) ? (offset & 1) | (v->gc[4] & 2) : v->gc[4] & 3;
    } else {
        *at = offset;
        *write_planes = map_mask;
        *read_plane = v->gc[4] & 3;
    }
    *at &= v->plane_mask;
}

uint8_t pc_vga_mem_peek_raw(const PcVga *v, uint32_t address)
{
    uint32_t offset = address - v->window_base, at;
    unsigned planes, plane;
    if (offset >= v->window_size) {
        return 0xFF;
    }
    locate(v, offset, &at, &planes, &plane);
    return v->vram[at * 4 + plane];
}

void pc_vga_mem_poke_raw(PcVga *v, uint32_t address, uint8_t value)
{
    uint32_t offset = address - v->window_base, at;
    unsigned planes, plane, p;
    if (offset >= v->window_size) {
        return;
    }
    locate(v, offset, &at, &planes, &plane);
    for (p = 0; p < 4; p++) {
        if (planes & (1u << p)) {
            v->vram[at * 4 + p] = value;
        }
    }
    v->changes++;
}

uint8_t pc_vga_mem_read(PcVga *v, uint32_t address, bool take)
{
    uint32_t offset = address - v->window_base, at;
    unsigned planes, plane, p;
    uint8_t latch[4], result;
    if (offset >= v->window_size) {
        return 0xFF;
    }
    locate(v, offset, &at, &planes, &plane);
    for (p = 0; p < 4; p++) {
        latch[p] = v->vram[at * 4 + p];
    }
    if (take) {
        memcpy(v->latch, latch, sizeof(latch));
    }
    if (!(v->gc[5] & 0x08)) {
        return latch[plane];
    }
    /* read mode 1: the bits whose colour matches the colour compare */
    result = 0xFF;
    for (p = 0; p < 4; p++) {
        if (v->gc[7] & (1u << p)) {
            result &= (uint8_t)((v->gc[2] & (1u << p)) ? latch[p] : ~latch[p]);
        }
    }
    return result;
}

static uint8_t logical(const PcVga *v, uint8_t value, uint8_t latch)
{
    switch ((v->gc[3] >> 3) & 3) {
    case 1:  return value & latch;
    case 2:  return value | latch;
    case 3:  return value ^ latch;
    default: return value;
    }
}

void pc_vga_mem_write(PcVga *v, uint32_t address, uint8_t value)
{
    uint32_t offset = address - v->window_base, at;
    unsigned planes, plane, p, rotate = v->gc[3] & 7;
    uint8_t rotated, mask = v->gc[8];
    uint8_t *cell;
    if (offset >= v->window_size) {
        return;
    }
    locate(v, offset, &at, &planes, &plane);
    cell = v->vram + at * 4;
    v->changes++;
    if ((v->gc[5] & 3) == 0 && v->gc[1] == 0 && (v->gc[3] & 0x1F) == 0 && mask == 0xFF) {
        for (p = 0; p < 4; p++) {   /* the common case: the byte as it is */
            if (planes & (1u << p)) {
                cell[p] = value;
            }
        }
        return;
    }
    rotated = (uint8_t)((value >> rotate) | (value << ((8 - rotate) & 7)));
    for (p = 0; p < 4; p++) {
        uint8_t d, m = mask, set = (v->gc[0] >> p) & 1 ? 0xFF : 0x00;
        if (!(planes & (1u << p))) {
            continue;
        }
        switch (v->gc[5] & 3) {
        case 0:  d = logical(v, (v->gc[1] >> p) & 1 ? set : rotated, v->latch[p]); break;
        case 1:  d = v->latch[p]; m = 0xFF; break;
        case 2:  d = logical(v, (value >> p) & 1 ? 0xFF : 0x00, v->latch[p]); break;
        default: d = logical(v, set, v->latch[p]); m = rotated & mask; break;
        }
        cell[p] = (uint8_t)((d & m) | (v->latch[p] & ~m));
    }
}

void pc_vga_load_font(PcVga *v, const uint8_t *glyphs, unsigned height, unsigned first,
                      unsigned count)
{
    unsigned i, line;
    if (height > PC_VGA_GLYPH_BYTES) {
        height = PC_VGA_GLYPH_BYTES;
    }
    for (i = 0; i < count && first + i < 256; i++) {
        uint32_t at = (first + i) * PC_VGA_GLYPH_BYTES;
        for (line = 0; line < PC_VGA_GLYPH_BYTES; line++) {
            v->vram[(at + line) * 4 + 2] = line < height ? glyphs[i * height + line] : 0;
        }
    }
    v->changes++;
}
