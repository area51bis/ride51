/*
 * emu/bios/bios_video.c - INT 10h, the video BIOS of the machine's adapter
 * (the SVGA's, the VGA's, the EGA's, the CGA's, the MDA's or the Hercules':
 * D-058, D-126).
 *
 * Setting a mode programs the adapter's registers from the mode's table
 * (bios_modes.c) through the ports (the 6845 of the CGA or the MDA from
 * the table INT 1Dh points at), loads the DAC (VGA), clears the screen and fills the BIOS
 * data area, as the adapter's BIOS does. Text services work on the memory
 * of the page they name, with the geometry kept in the data area
 * (programs that change it there are followed).
 *
 * Modes of the VGA: text 0 and 1 (40x25), 2 and 3 (80x25 color), 7
 * (80x25 mono), with 8, 14 and 16-line fonts (25, 28 or 50 rows: INT
 * 10h/11h); graphics 0Dh (320x200), 0Eh (640x200), 10h (640x350), 11h
 * (640x480 mono), 12h (640x480) in 16 colors, 13h (320x200, 256 colors,
 * IBM's default palette) and the CGA's 4 and 5 (320x200, 4 colors) and 6
 * (640x200, 2 colors) at B8000h with their interleaved scan lines, with
 * pixels (AH=0Ch/0Dh), characters, teletype and scrolling drawn in them
 * (bios_graphics.c). The 200-line modes (4, 5, 6, 0Dh, 0Eh) get the DAC
 * of the CGA's 16 colors, as IBM's VGA BIOS loads them. The EGA's: text
 * 0-3 in 350 lines with the 8x14 font, 4-6, 0Dh, 0Eh, 10h. The CGA's:
 * 0-6. The MDA's and the Hercules': 7. Asking for a mode the adapter
 * lacks leaves the mode unchanged.
 *
 * Functions by adapter: the CGA's, MDA's and Hercules' BIOS (the AT's)
 * has 00h-0Fh and 13h; the EGA's also 10h (AL 00h-03h), 11h and 12h (BL=10h); the VGA's all;
 * the SVGA's the VGA's and VBE (4Fh, bios_vbe.c).
 * The EGA's registers are write-only, so its BIOS goes by the mode's
 * table where the VGA's reads them back.
 *
 * Fonts: the ROM holds 8x16, 8x14 and 8x8 fonts of code page 437 drawn
 * from the project's font; a mode set loads the 8x16 one into the VGA's
 * character generator, and AH=11h loads the ROM's or a program's.
 *
 * Limits: the 8x14 and 8x8 fonts are cut and merged from the 8x16 one, not
 * drawn for their sizes; one font in the generator (no font blocks).
 * AH=12h/30h (scan lines) is accepted but text keeps the mode's lines (400
 * on the VGA). The EGA's BIOS is for an enhanced
 * color display (no monochrome EGA). AH=1Ch (save and restore state) is not supported.
 * The bell (07h) sounds 896 Hz for a quarter of a second without making
 * the caller wait, where a BIOS would.
 */
#include "emu/bios/bios_internal.h"

#include "core/assert.h"

#include <string.h>

/* ---- Geometry and memory ------------------------------------------------ */

static unsigned columns(const Bios *b)
{
    unsigned c = bios_bda16(b, BDA_COLUMNS);
    return c != 0 ? c : 80;
}

static unsigned rows(const Bios *b)
{
    return bios_bda8(b, BDA_ROWS) + 1u;
}

static uint16_t crtc_port(const Bios *b)
{
    return bios_bda16(b, BDA_CRTC_PORT);
}

static void crtc_write(Bios *b, unsigned index, unsigned value)
{
    bios_out(b, crtc_port(b), (uint8_t)index);
    bios_out(b, (uint16_t)(crtc_port(b) + 1), (uint8_t)value);
}

/* Byte offset in video memory of a cell of `page`. */
static uint32_t cell_offset(const Bios *b, unsigned page, unsigned row, unsigned col)
{
    return (uint32_t)page * bios_bda16(b, BDA_PAGE_SIZE) + (row * columns(b) + col) * 2u;
}

/* Where text memory is: B0000h for the monochrome mode, else B8000h. */
static uint32_t text_base(const Bios *b)
{
    return bios_bda16(b, BDA_CRTC_PORT) == 0x3B4 ? 0xB0000u : 0xB8000u;
}

/* Text memory, through the CPU's view of the window (the CPU's decoded
 * code there stays right). */
static uint32_t text_linear(const Bios *b, uint32_t offset)
{
    return text_base(b) + (offset & 0x7FFF);
}

static uint16_t cell_get(const Bios *b, unsigned page, unsigned row, unsigned col)
{
    return x86_cpu_peek16(b->cpu, text_linear(b, cell_offset(b, page, row, col)));
}

static void cell_set(Bios *b, unsigned page, unsigned row, unsigned col, uint16_t cell)
{
    x86_cpu_poke16(b->cpu, text_linear(b, cell_offset(b, page, row, col)), cell);
}

/* ---- Cursor ------------------------------------------------------------- */

static void cursor_get(const Bios *b, unsigned page, unsigned *row, unsigned *col)
{
    uint16_t pos = bios_bda16(b, BDA_CURSOR_POS + (page & 7) * 2);
    *row = pos >> 8;
    *col = pos & 0xFF;
}

/* Moves the cursor of `page` (and the hardware cursor, on the active page). */
static void cursor_set(Bios *b, unsigned page, unsigned row, unsigned col)
{
    page &= 7;
    bios_set_bda16(b, BDA_CURSOR_POS + page * 2, row << 8 | col);
    if (page == bios_bda8(b, BDA_ACTIVE_PAGE)) {
        unsigned at = cell_offset(b, page, row, col) / 2;
        crtc_write(b, 0x0E, at >> 8);
        crtc_write(b, 0x0F, at & 0xFF);
    }
}

/* AH=01h: CGA-style cursor lines are scaled to the character height when
 * cursor emulation is on (data area 87h bit 0 clear). */
static void cursor_shape(Bios *b, unsigned start, unsigned end)
{
    unsigned height = bios_bda16(b, BDA_CHAR_HEIGHT);
    bios_set_bda16(b, BDA_CURSOR_TYPE, start << 8 | end);
    if (!(bios_bda8(b, BDA_VIDEO_CONTROL) & 0x01) && !(start & 0x20) && end < 8 && height > 8) {
        if (end > 3) {
            end += height - 9;
        }
        if (start > 3) {
            start += height - 9;
        }
    }
    crtc_write(b, 0x0A, start);
    crtc_write(b, 0x0B, end);
}

/* ---- Scrolling and writing --------------------------------------------- */

/* Scrolls the window (top, left)-(bottom, right) of `page` by `lines` (0:
 * clear it), up or down, filling with blanks of `attr`. */
static void scroll(Bios *b, unsigned page, unsigned top, unsigned left, unsigned bottom,
                   unsigned right, unsigned lines, unsigned attr, bool up)
{
    unsigned height, r, c;
    if (right >= columns(b)) {
        right = columns(b) - 1;
    }
    if (bottom >= rows(b)) {
        bottom = rows(b) - 1;
    }
    if (top > bottom || left > right) {
        return;
    }
    if (bios_video_kind(b) != BIOS_TEXT) {
        bios_gfx_scroll(b, top, left, bottom, right, lines, attr, up);
        return;
    }
    height = bottom - top + 1;
    if (lines == 0 || lines > height) {
        lines = height;
    }
    for (r = 0; r < height; r++) {
        unsigned dst = up ? top + r : bottom - r;
        bool blank = r + lines >= height;
        unsigned src = up ? dst + lines : dst - lines;
        for (c = left; c <= right; c++) {
            cell_set(b, page, dst, c,
                     blank ? (uint16_t)(attr << 8 | ' ') : cell_get(b, page, src, c));
        }
    }
}

/* Writes `ch` (and `attr` if not negative) `count` times from the cursor. */
static void write_cells(Bios *b, unsigned page, unsigned ch, int attr, unsigned count)
{
    unsigned row, col, cols = columns(b);
    uint32_t at;
    cursor_get(b, page, &row, &col);
    if (bios_video_kind(b) != BIOS_TEXT) {
        for (at = row * cols + col; count > 0 && at < cols * rows(b); count--, at++) {
            bios_gfx_char(b, at / cols, at % cols, ch, attr >= 0 ? (unsigned)attr : 0x0F);
        }
        return;
    }
    for (at = row * cols + col; count > 0 && at < cols * rows(b); count--, at++) {
        uint16_t old = cell_get(b, page, at / cols, at % cols);
        unsigned a = attr >= 0 ? (unsigned)attr : old >> 8;
        cell_set(b, page, at / cols, at % cols, (uint16_t)(a << 8 | ch));
    }
}

/* Teletype output of one character on `page`; `attr` < 0 keeps the cell's. */
static void teletype(Bios *b, unsigned page, unsigned ch, int attr)
{
    unsigned row, col;
    cursor_get(b, page, &row, &col);
    switch (ch) {
    case 0x07: bios_beep(b); break;
    case 0x08: if (col > 0) { col--; } break;
    case 0x0A: row++; break;
    case 0x0D: col = 0; break;
    default: {
        if (bios_video_kind(b) != BIOS_TEXT) {
            bios_gfx_char(b, row, col, ch, attr >= 0 ? (unsigned)attr : 0x0F);
        } else {
            uint16_t old = cell_get(b, page, row, col);
            unsigned a = attr >= 0 ? (unsigned)attr : old >> 8;
            cell_set(b, page, row, col, (uint16_t)(a << 8 | ch));
        }
        if (++col >= columns(b)) {
            col = 0;
            row++;
        }
        break;
    }
    }
    if (row >= rows(b)) {
        unsigned fill = bios_video_kind(b) != BIOS_TEXT
                            ? 0 : cell_get(b, page, rows(b) - 1, col) >> 8u;
        scroll(b, page, 0, 0, rows(b) - 1, columns(b) - 1, 1, fill, true);
        row = rows(b) - 1;
    }
    cursor_set(b, page, row, col);
}

void bios_video_print(Bios *b, const char *text)
{
    for (; *text != '\0'; text++) {
        teletype(b, bios_bda8(b, BDA_ACTIVE_PAGE), (uint8_t)*text, -1);
    }
}

/* ---- Modes -------------------------------------------------------------- */

static PcVideoAdapter adapter(const Bios *b)
{
    return b->m->video;
}

/* The CGA, the MDA and the Hercules: a 6845 and the AT's BIOS, no EGA or
 * VGA registers. */
static bool crtc_card(const Bios *b)
{
    return pc_video_card(adapter(b)) != PC_VIDEO_CARD_VGA;
}

/* The scan lines the next text mode gets (data area 89h: bit 7 200, bit
 * 4 400, neither 350; INT 10h/12h BL=30h sets them). */
static unsigned selected_lines(const Bios *b)
{
    unsigned flags = bios_bda8(b, BDA_VGA_FLAGS);
    return (flags & 0x80) ? 200u : (flags & 0x10) ? 400u : 350u;
}

/* The current mode's entry (NULL if a program set one the BIOS lacks). */
static const BiosVideoMode *current_mode(const Bios *b)
{
    return bios_video_mode(adapter(b), bios_bda8(b, BDA_VIDEO_MODE), b->text_lines);
}

unsigned bios_video_kind(const Bios *b)
{
    const BiosVideoMode *vm = current_mode(b);
    if (b->vbe_mode != 0) {
        return bios_vbe_kind(b);
    }
    return vm != NULL ? vm->kind : BIOS_TEXT;
}

/* The DAC's first 64 entries for the attribute values: the EGA's 64
 * colors (rgbRGB), the CGA's 16 (bit 4 the intensity; dark yellow is
 * brown), or grey levels for the monochrome attributes. */
void bios_video_load_dac(Bios *b, unsigned dac)
{
    unsigned i;
    bios_out(b, 0x3C6, 0xFF);
    bios_out(b, 0x3C8, 0);
    for (i = 0; i < 64; i++) {
        unsigned r, g, bl;
        if (dac == DAC_MONO) {
            r = g = bl = ((i & 0x10) ? 0x15 : 0) + ((i & 0x08) ? 0x2A : 0);
        } else if (dac == DAC_CGA) {
            unsigned intensity = (i & 0x10) ? 21 : 0;
            r = ((i >> 2) & 1) * 42 + intensity;
            g = ((i >> 1) & 1) * 42 + intensity;
            bl = (i & 1) * 42 + intensity;
            if ((i & 0x17) == 0x06) {
                g = 21;   /* brown */
            }
        } else {
            r = (((i >> 2) & 1) * 2 + ((i >> 5) & 1)) * 21;
            g = (((i >> 1) & 1) * 2 + ((i >> 4) & 1)) * 21;
            bl = ((i & 1) * 2 + ((i >> 3) & 1)) * 21;
        }
        bios_out(b, 0x3C9, (uint8_t)r);
        bios_out(b, 0x3C9, (uint8_t)g);
        bios_out(b, 0x3C9, (uint8_t)bl);
    }
}

/* The EGA's and VGA's registers from the mode's table. */
static void program_vga(Bios *b, const BiosVideoMode *vm)
{
    uint16_t crtc = vm->mono ? 0x3B4 : 0x3D4;
    unsigned i;
    bios_out(b, 0x3C4, 0);
    bios_out(b, 0x3C5, 0x01);   /* synchronous reset while the clock changes */
    for (i = 0; i < 4; i++) {
        bios_out(b, 0x3C4, (uint8_t)(i + 1));
        bios_out(b, 0x3C5, vm->seq[i]);
    }
    bios_out(b, 0x3C2, vm->misc);
    bios_out(b, 0x3C4, 0);
    bios_out(b, 0x3C5, 0x03);
    bios_out(b, crtc, 0x11);
    bios_out(b, (uint16_t)(crtc + 1), 0x00);   /* unprotect registers 0-7 */
    for (i = 0; i < sizeof(vm->crtc); i++) {
        bios_out(b, crtc, (uint8_t)i);
        bios_out(b, (uint16_t)(crtc + 1), vm->crtc[i]);
    }
    (void)bios_in(b, (uint16_t)(crtc + 6));   /* the attribute flip-flop to index */
    for (i = 0; i < sizeof(vm->attr); i++) {
        bios_out(b, 0x3C0, (uint8_t)i);
        bios_out(b, 0x3C0, vm->attr[i]);
    }
    bios_out(b, 0x3C0, 0x20);   /* palette on: display */
    for (i = 0; i < sizeof(vm->gc); i++) {
        bios_out(b, 0x3CE, (uint8_t)i);
        bios_out(b, 0x3CF, vm->gc[i]);
    }
}

/* The CGA's or MDA's 6845 from the table INT 1Dh points at (four sets
 * of 16 registers: 40 and 80-column text, graphics, monochrome), then the
 * mode register and the CGA's color select, as the AT's BIOS does it. */
static void program_crtc(Bios *b, const BiosVideoMode *vm)
{
    static const uint8_t SET[8] = { 0, 0, 1, 1, 2, 2, 2, 3 };
    uint32_t table = bios_linear(x86_cpu_peek16(b->cpu, 0x1D * 4 + 2),
                                 x86_cpu_peek16(b->cpu, 0x1D * 4)) + SET[vm->mode & 7] * 16u;
    uint16_t crtc = vm->mono ? 0x3B4 : 0x3D4, mode = (uint16_t)(crtc + 4);
    unsigned i;
    bios_out(b, mode, (uint8_t)(vm->mode_control & ~0x08));   /* video off meanwhile */
    for (i = 0; i < 16; i++) {
        bios_out(b, crtc, (uint8_t)i);
        bios_out(b, (uint16_t)(crtc + 1), x86_cpu_peek8(b->cpu, table + i));
    }
    bios_out(b, mode, vm->mode_control);
    if (!vm->mono) {
        bios_out(b, 0x3D9, vm->kind == BIOS_CGA2 ? 0x3F : 0x30);
    }
}

static void program_registers(Bios *b, const BiosVideoMode *vm)
{
    if (crtc_card(b)) {
        program_crtc(b, vm);
    } else {
        program_vga(b, vm);
    }
}

/* Loads `count` glyphs of `height` bytes from guest memory at `linear`
 * into the character generator from character `first`. */
static void load_glyphs(Bios *b, uint32_t linear, unsigned height, unsigned first,
                        unsigned count)
{
    uint8_t glyphs[256 * 32];
    unsigned i;
    if (height == 0 || height > 32 || count == 0) {
        return;
    }
    if (first + count > 256) {
        count = 256 - first;
    }
    for (i = 0; i < count * height; i++) {
        glyphs[i] = x86_cpu_peek8(b->cpu, linear + i);
    }
    pc_vga_load_font(&b->m->vga, glyphs, height, first, count);
}

static void load_rom_font(Bios *b, unsigned height)
{
    load_glyphs(b, PC_ROM_BASE + bios_rom_font(height), height, 0, 256);
}

/* Character height `height` (8, 14 or 16) on the current text mode: the
 * CRTC's cell height and cursor, and the rows of the data area. */
static void set_char_height(Bios *b, unsigned height)
{
    const BiosVideoMode *vm = current_mode(b);
    unsigned display_lines = vm != NULL ? vm->rows * vm->char_height : 400u;
    unsigned row_count = display_lines / height;
    crtc_write(b, 0x09, (vm != NULL ? vm->crtc[9] & 0xE0u : 0) | (height - 1));
    bios_set_bda16(b, BDA_CHAR_HEIGHT, height);
    bios_set_bda8(b, BDA_ROWS, row_count - 1);
    bios_set_bda16(b, BDA_PAGE_SIZE, (row_count * columns(b) * 2 + 0xFF) & ~0xFFu);
    cursor_shape(b, 6, 7);
}

/* INT 43h: the ROM font that graphics modes draw with: of the mode's
 * height, or in the CGA's modes characters 00h-7Fh where the AT has them
 * (INT 1Fh points at the rest). */
static void set_font_vector(Bios *b, unsigned kind, unsigned height)
{
    bool cga = kind == BIOS_CGA4 || kind == BIOS_CGA2;
    x86_cpu_poke16(b->cpu, 0x43 * 4, cga ? BIOS_FONT_8X8 : bios_rom_font(height));
    x86_cpu_poke16(b->cpu, 0x43 * 4 + 2, BIOS_SEG);
}

/* The data area's bytes 87h-8Ah: the EGA's and VGA's state (none on the
 * CGA, MDA and Hercules): EGA switches 9 (enhanced color display), the
 * VGA's 400 lines and its display combination (VGA with a color display). */
static void set_state_bytes(Bios *b, unsigned request)
{
    static const uint8_t SWITCHES[PC_VIDEO_ADAPTER_COUNT] = { 0x09, 0x09, 0x00, 0x09, 0, 0 };
    static const uint8_t FLAGS[PC_VIDEO_ADAPTER_COUNT] = { 0x01, 0x00, 0x00, 0x01, 0, 0 };
    static const uint8_t DCC[PC_VIDEO_ADAPTER_COUNT] = { 0x08, 0x00, 0x00, 0x08, 0, 0 };
    unsigned control = (bios_bda8(b, BDA_VIDEO_CONTROL) & 0x01) | 0x60 | (request & 0x80);
    unsigned lines = FLAGS[adapter(b)] != 0 ? bios_bda8(b, BDA_VGA_FLAGS) & 0x90u : 0;
    bios_set_bda8(b, BDA_VIDEO_CONTROL, crtc_card(b) ? 0 : control);
    bios_set_bda8(b, BDA_VIDEO_SWITCHES, SWITCHES[adapter(b)]);
    bios_set_bda8(b, BDA_VGA_FLAGS, (uint8_t)(FLAGS[adapter(b)] | lines));
    bios_set_bda8(b, BDA_DCC, DCC[adapter(b)]);
}

/* The data area and the screen after a mode set of `kind` in `columns` x
 * `rows` characters of `height` lines: the font (text) and INT 43h, the
 * pages and cursors, the screen cleared unless `keep`, the cursor at the
 * top left. */
static void screen_state(Bios *b, unsigned kind, unsigned columns, unsigned rows,
                         unsigned height, uint16_t page_size, bool mono, bool keep)
{
    unsigned i;
    if (kind == BIOS_TEXT && !crtc_card(b)) {
        load_rom_font(b, height);   /* the CGA's and MDA's characters are their own ROM's */
    }
    set_font_vector(b, kind, height);
    bios_set_bda16(b, BDA_COLUMNS, columns);
    bios_set_bda16(b, BDA_PAGE_SIZE, page_size);
    bios_set_bda16(b, BDA_PAGE_START, 0);
    for (i = 0; i < 8; i++) {
        bios_set_bda16(b, BDA_CURSOR_POS + i * 2, 0);
    }
    bios_set_bda8(b, BDA_ACTIVE_PAGE, 0);
    bios_set_bda16(b, BDA_CRTC_PORT, mono ? 0x3B4 : 0x3D4);
    bios_set_bda8(b, BDA_ROWS, (uint8_t)(rows - 1));
    bios_set_bda16(b, BDA_CHAR_HEIGHT, height);
    bios_set_bda16(b, BDA_EQUIPMENT,
                   (bios_bda16(b, BDA_EQUIPMENT) & ~0x30u) | (mono ? 0x30u : 0x20u));
    if (!keep && kind != BIOS_TEXT) {
        bios_gfx_clear(b);
    } else if (!keep) {
        for (i = 0; i < 0x8000; i += 2) {
            x86_cpu_poke16(b->cpu, text_base(b) + i, 0x0720);
        }
    }
    cursor_shape(b, 6, 7);
    cursor_set(b, 0, 0, 0);
}

static bool set_mode(Bios *b, unsigned request)
{
    const BiosVideoMode *vm = bios_video_mode(adapter(b), request & 0x7F, selected_lines(b));
    if (vm == NULL) {
        return false;
    }
    program_registers(b, vm);
    bios_vbe_leave(b);
    bios_set_bda8(b, BDA_VIDEO_MODE, vm->mode);
    b->text_lines = (uint16_t)(vm->rows * vm->char_height);
    if (vm->dac == DAC_256) {
        bios_gfx_load_dac256(b);
    } else if (vm->dac != DAC_NONE) {
        bios_video_load_dac(b, vm->dac);
    }
    bios_set_bda8(b, BDA_MODE_CONTROL, vm->mode_control);
    bios_set_bda8(b, BDA_PALETTE, vm->kind == BIOS_CGA2 ? 0x3F : 0x30);
    set_state_bytes(b, request);
    screen_state(b, vm->kind, vm->columns, vm->rows, vm->char_height, vm->page_size, vm->mono,
                 (request & 0x80) != 0);
    return true;
}

void bios_video_text_mode(Bios *b, unsigned columns, unsigned rows, unsigned height, bool keep)
{
    unsigned bytes = columns * rows * 2;
    bios_set_bda8(b, BDA_MODE_CONTROL, 0x29);
    screen_state(b, BIOS_TEXT, columns, rows, height, (uint16_t)((bytes + 0xFF) & ~0xFFu), false,
                 keep);
}

void bios_video_init(Bios *b)
{
    bios_set_bda8(b, BDA_VGA_FLAGS, 0x10);   /* 400 lines on the VGA */
    set_mode(b, pc_video_card(adapter(b)) == PC_VIDEO_CARD_MDA ? 0x07 : 0x03);
}

/* ---- INT 10h ------------------------------------------------------------ */

typedef void (*VideoFn)(Bios *b, X86State *s);

static void f_set_mode(Bios *b, X86State *s)
{
    set_mode(b, bios_r8(s, X86_AL));
}

static void f_cursor_shape(Bios *b, X86State *s)
{
    cursor_shape(b, bios_r8(s, X86_CH), bios_r8(s, X86_CL));
}

static void f_cursor_set(Bios *b, X86State *s)
{
    cursor_set(b, bios_r8(s, X86_BH), bios_r8(s, X86_DH), bios_r8(s, X86_DL));
}

static void f_cursor_get(Bios *b, X86State *s)
{
    unsigned row, col;
    cursor_get(b, bios_r8(s, X86_BH), &row, &col);
    bios_set_r16(s, X86_EDX, row << 8 | col);
    bios_set_r16(s, X86_ECX, bios_bda16(b, BDA_CURSOR_TYPE));
}

static void f_light_pen(Bios *b, X86State *s)
{
    CORE_UNUSED(b);
    bios_set_r8(s, X86_AH, 0);   /* not triggered */
}

static void f_select_page(Bios *b, X86State *s)
{
    unsigned page = bios_r8(s, X86_AL) & 7, row, col;
    unsigned start = page * bios_bda16(b, BDA_PAGE_SIZE);
    bios_set_bda8(b, BDA_ACTIVE_PAGE, page);
    bios_set_bda16(b, BDA_PAGE_START, start);
    crtc_write(b, 0x0C, (start / 2) >> 8);
    crtc_write(b, 0x0D, (start / 2) & 0xFF);
    cursor_get(b, page, &row, &col);
    cursor_set(b, page, row, col);
}

static void f_scroll(Bios *b, X86State *s)
{
    scroll(b, bios_bda8(b, BDA_ACTIVE_PAGE), bios_r8(s, X86_CH), bios_r8(s, X86_CL),
           bios_r8(s, X86_DH), bios_r8(s, X86_DL), bios_r8(s, X86_AL), bios_r8(s, X86_BH),
           bios_r8(s, X86_AH) == 0x06);
}

static void f_read_cell(Bios *b, X86State *s)
{
    unsigned row, col, page = bios_r8(s, X86_BH) & 7;
    cursor_get(b, page, &row, &col);
    bios_set_r16(s, X86_EAX, bios_video_kind(b) == BIOS_TEXT ? cell_get(b, page, row, col) : 0);
}

static void f_write_cells(Bios *b, X86State *s)
{
    write_cells(b, bios_r8(s, X86_BH) & 7, bios_r8(s, X86_AL),
                bios_r8(s, X86_AH) == 0x09 ? (int)bios_r8(s, X86_BL) : -1, bios_r16(s, X86_ECX));
}

/* The CGA's color select (data area 66h: bits 0-3 the background, or
 * the border in text modes; bit 4 intensity; bit 5 the palette) through
 * the attribute controller, as a VGA BIOS emulates it: in modes 4 and 5
 * color 0 is the background and 1-3 green, red, brown (palette 0) or
 * cyan, magenta, white (palette 1). */
static void attr_write(Bios *b, unsigned index, unsigned value);

static void cga_colors(Bios *b)
{
    const BiosVideoMode *vm = current_mode(b);
    unsigned select = bios_bda8(b, BDA_PALETTE), i;
    unsigned color = (select & 0x07) | (select & 0x08) << 1;   /* the CGA DAC's IRGB */
    if (adapter(b) == PC_VIDEO_CGA) {
        bios_out(b, 0x3D9, (uint8_t)(select & 0x3F));   /* the CGA's own register */
        return;
    }
    if (crtc_card(b)) {
        return;   /* the MDA's and Hercules' have no colors */
    }
    if (bios_video_kind(b) != BIOS_CGA4) {
        attr_write(b, 0x11, vm != NULL ? vm->attr[select & 0x0F] : color);   /* the border */
        return;
    }
    attr_write(b, 0x11, color);
    attr_write(b, 0, color);
    for (i = 1; i < 4; i++) {
        attr_write(b, i, i * 2 + ((select >> 5) & 1) + (select & 0x10));
    }
}

/* AH=0Bh: BH=0 sets the background (border in text modes) and intensity,
 * BH=1 the palette of modes 4 and 5. */
static void f_cga_palette(Bios *b, X86State *s)
{
    unsigned select = bios_bda8(b, BDA_PALETTE), bl = bios_r8(s, X86_BL);
    if (bios_r8(s, X86_BH) == 0) {
        select = (select & 0xE0) | (bl & 0x1F);
    } else if (bios_r8(s, X86_BH) == 1) {
        select = (select & 0xDF) | (bl & 1) << 5;
    } else {
        return;
    }
    bios_set_bda8(b, BDA_PALETTE, select);
    cga_colors(b);
}

/* AH=0Ch: pixel AL at CX, DX (AL bit 7: XOR, but in mode 13h); AH=0Dh reads one. */
static void f_write_pixel(Bios *b, X86State *s)
{
    if (bios_video_kind(b) != BIOS_TEXT) {
        bios_gfx_pixel(b, bios_r16(s, X86_ECX), bios_r16(s, X86_EDX), bios_r8(s, X86_AL));
    }
}

static void f_read_pixel(Bios *b, X86State *s)
{
    unsigned color = 0;
    if (bios_video_kind(b) != BIOS_TEXT) {
        color = bios_gfx_read_pixel(b, bios_r16(s, X86_ECX), bios_r16(s, X86_EDX));
    }
    bios_set_r8(s, X86_AL, color);
}

void bios_teletype(Bios *b, uint8_t ch)
{
    teletype(b, bios_bda8(b, BDA_ACTIVE_PAGE), ch, -1);
}

/* AH=0Eh: in graphics modes BL is the color. */
static void f_teletype(Bios *b, X86State *s)
{
    int color = bios_video_kind(b) != BIOS_TEXT ? (int)bios_r8(s, X86_BL) : -1;
    teletype(b, bios_bda8(b, BDA_ACTIVE_PAGE), bios_r8(s, X86_AL), color);
}

static void f_get_mode(Bios *b, X86State *s)
{
    bios_set_r8(s, X86_AL, bios_bda8(b, BDA_VIDEO_MODE) | (bios_bda8(b, BDA_VIDEO_CONTROL) & 0x80));
    bios_set_r8(s, X86_AH, columns(b));
    bios_set_r8(s, X86_BH, bios_bda8(b, BDA_ACTIVE_PAGE));
}

/* AH=10h: attribute controller and DAC. */
static void attr_write(Bios *b, unsigned index, unsigned value)
{
    (void)bios_in(b, (uint16_t)(crtc_port(b) + 6));
    bios_out(b, 0x3C0, (uint8_t)index);
    bios_out(b, 0x3C0, (uint8_t)value);
    bios_out(b, 0x3C0, 0x20);
}

static uint8_t attr_read(Bios *b, unsigned index)
{
    uint8_t v;
    (void)bios_in(b, (uint16_t)(crtc_port(b) + 6));
    bios_out(b, 0x3C0, (uint8_t)index);
    v = bios_in(b, 0x3C1);
    (void)bios_in(b, (uint16_t)(crtc_port(b) + 6));
    bios_out(b, 0x3C0, 0x20);
    return v;
}

static void dac_write(Bios *b, unsigned index, unsigned r, unsigned g, unsigned bl)
{
    bios_out(b, 0x3C8, (uint8_t)index);
    bios_out(b, 0x3C9, (uint8_t)r);
    bios_out(b, 0x3C9, (uint8_t)g);
    bios_out(b, 0x3C9, (uint8_t)bl);
}

static void dac_read(Bios *b, unsigned index, uint8_t rgb[3])
{
    bios_out(b, 0x3C7, (uint8_t)index);
    rgb[0] = bios_in(b, 0x3C9);
    rgb[1] = bios_in(b, 0x3C9);
    rgb[2] = bios_in(b, 0x3C9);
}

/* The attribute controller's mode register: read back on the VGA; the
 * EGA's is write-only, so its BIOS goes by the mode's value. */
static uint8_t attr_mode(Bios *b)
{
    const BiosVideoMode *vm = current_mode(b);
    if (adapter(b) != PC_VIDEO_EGA) {
        return attr_read(b, 0x10);
    }
    return vm != NULL ? vm->attr[0x10] : 0;
}

/* AH=10h (AL 00h-03h on the EGA, all on the VGA). */
static void f_palette(Bios *b, X86State *s)
{
    uint32_t table = bios_linear(s->seg[X86_ES].selector, bios_r16(s, X86_EDX));
    unsigned i, first = bios_r16(s, X86_EBX), count = bios_r16(s, X86_ECX);
    uint8_t rgb[3];
    if (adapter(b) == PC_VIDEO_EGA && bios_r8(s, X86_AL) > 0x03) {
        return;
    }
    switch (bios_r8(s, X86_AL)) {
    case 0x00: attr_write(b, bios_r8(s, X86_BL) & 0x1F, bios_r8(s, X86_BH)); break;
    case 0x01: attr_write(b, 0x11, bios_r8(s, X86_BH)); break;
    case 0x02:
        for (i = 0; i < 17; i++) {
            attr_write(b, i < 16 ? i : 0x11, x86_cpu_peek8(b->cpu, table + i));
        }
        break;
    case 0x03:   /* BL=0: background intensity, 1: blink */
        attr_write(b, 0x10, (attr_mode(b) & ~0x08u) | (bios_r8(s, X86_BL) ? 0x08u : 0));
        bios_set_bda8(b, BDA_MODE_CONTROL, (bios_bda8(b, BDA_MODE_CONTROL) & ~0x20u) |
                                               (bios_r8(s, X86_BL) ? 0x20u : 0));
        break;
    case 0x07: bios_set_r8(s, X86_BH, attr_read(b, bios_r8(s, X86_BL) & 0x1F)); break;
    case 0x08: bios_set_r8(s, X86_BH, attr_read(b, 0x11)); break;
    case 0x09:
        for (i = 0; i < 17; i++) {
            x86_cpu_poke8(b->cpu, table + i, attr_read(b, i < 16 ? i : 0x11));
        }
        break;
    case 0x10:
        dac_write(b, first & 0xFF, bios_r8(s, X86_DH), bios_r8(s, X86_CH), bios_r8(s, X86_CL));
        break;
    case 0x12:
        for (i = 0; i < count && first + i < 256; i++) {
            dac_write(b, first + i, x86_cpu_peek8(b->cpu, table + i * 3),
                      x86_cpu_peek8(b->cpu, table + i * 3 + 1),
                      x86_cpu_peek8(b->cpu, table + i * 3 + 2));
        }
        break;
    case 0x15:
        dac_read(b, first & 0xFF, rgb);
        bios_set_r8(s, X86_DH, rgb[0]);
        bios_set_r8(s, X86_CH, rgb[1]);
        bios_set_r8(s, X86_CL, rgb[2]);
        break;
    case 0x17:
        for (i = 0; i < count && first + i < 256; i++) {
            dac_read(b, first + i, rgb);
            x86_cpu_poke8(b->cpu, table + i * 3, rgb[0]);
            x86_cpu_poke8(b->cpu, table + i * 3 + 1, rgb[1]);
            x86_cpu_poke8(b->cpu, table + i * 3 + 2, rgb[2]);
        }
        break;
    case 0x18: bios_out(b, 0x3C6, (uint8_t)bios_r8(s, X86_BL)); break;
    case 0x19: bios_set_r8(s, X86_BL, bios_in(b, 0x3C6)); break;
    case 0x1A: bios_set_r16(s, X86_EBX, 0); break;   /* 4 pages of 64, page 0 */
    case 0x1B:   /* to grey: 30% red, 59% green, 11% blue */
        for (i = 0; i < count && first + i < 256; i++) {
            unsigned grey;
            dac_read(b, first + i, rgb);
            grey = (rgb[0] * 30u + rgb[1] * 59u + rgb[2] * 11u + 50u) / 100u;
            dac_write(b, first + i, grey, grey, grey);
        }
        break;
    default: break;
    }
}

/* AH=11h: character generator. 00h/10h load a program's glyphs (ES:BP,
 * CX characters from DX, BH bytes each), 01h/11h, 02h/12h and 04h/14h the
 * ROM's 8x14, 8x8 and 8x16 fonts; the 1xh forms also set the character
 * height and the rows. 30h tells where the fonts are. */
static void f_font(Bios *b, X86State *s)
{
    static const uint8_t HEIGHT[8] = { 0, 14, 8, 0, 16, 0, 0, 0 };
    unsigned al = bios_r8(s, X86_AL);
    unsigned height;
    if (al == 0x30) {
        static const uint16_t WHERE[8] = { 0, 0, BIOS_FONT_8X14, BIOS_FONTS_8X8,
                                           BIOS_FONTS_8X8 + 128 * 8, BIOS_NO_ALTERNATE,
                                           BIOS_FONT_8X16, BIOS_NO_ALTERNATE };
        unsigned which = bios_r8(s, X86_BH) & 7;
        uint16_t seg = BIOS_SEG, offset = WHERE[which];
        if (which < 2) {   /* the vectors 1Fh and 43h */
            offset = x86_cpu_peek16(b->cpu, (which ? 0x43u : 0x1Fu) * 4);
            seg = x86_cpu_peek16(b->cpu, (which ? 0x43u : 0x1Fu) * 4 + 2);
        }
        bios_set_r16(s, X86_ECX, bios_bda16(b, BDA_CHAR_HEIGHT));
        bios_set_r8(s, X86_DL, bios_bda8(b, BDA_ROWS));
        x86_cpu_load_segment(b->cpu, X86_ES, seg);
        bios_set_r16(s, X86_EBP, offset);
        return;
    }
    if (al == 0x00 || al == 0x10) {
        height = bios_r8(s, X86_BH);
        load_glyphs(b, s->seg[X86_ES].base + bios_r16(s, X86_EBP), height,
                    bios_r16(s, X86_EDX) & 0xFF, bios_r16(s, X86_ECX));
        if (al == 0x10 && height >= 8 && height <= 16) {
            set_char_height(b, height);
        }
        return;
    }
    height = HEIGHT[al & 7];
    if ((al & 0xEF) == 0x01 || (al & 0xEF) == 0x02 || (al & 0xEF) == 0x04) {
        load_rom_font(b, height);
        if (al & 0x10) {
            set_char_height(b, height);   /* rows recomputed */
        }
    }
}

/* AH=12h: alternate select (the EGA's BIOS has only BL=10h). */
static void f_alternate(Bios *b, X86State *s)
{
    if (adapter(b) == PC_VIDEO_EGA && bios_r8(s, X86_BL) != 0x10) {
        return;
    }
    switch (bios_r8(s, X86_BL)) {
    case 0x10:   /* EGA information */
        bios_set_r8(s, X86_BH, bios_bda16(b, BDA_CRTC_PORT) == 0x3B4 ? 1 : 0);
        bios_set_r8(s, X86_BL, 3);   /* 256 KB */
        bios_set_r8(s, X86_CH, 0);
        bios_set_r8(s, X86_CL, bios_bda8(b, BDA_VIDEO_SWITCHES) & 0x0F);
        break;
    case 0x34:   /* cursor emulation: AL=0 on, 1 off */
        bios_set_bda8(b, BDA_VIDEO_CONTROL,
                      (bios_bda8(b, BDA_VIDEO_CONTROL) & ~0x01u) | (bios_r8(s, X86_AL) & 1));
        bios_set_r8(s, X86_AL, 0x12);
        break;
    case 0x36: {   /* screen off (AL=1) or on (0) */
        bios_out(b, 0x3C4, 0x01);
        bios_out(b, 0x3C5,
                 (uint8_t)((bios_in(b, 0x3C5) & ~0x20) | (bios_r8(s, X86_AL) ? 0x20 : 0)));
        bios_set_r8(s, X86_AL, 0x12);
        break;
    }
    case 0x30: {   /* the text modes' scan lines from the next mode set: AL=0 200, 1 350, 2 400 */
        static const uint8_t LINES[3] = { 0x80, 0x00, 0x10 };
        unsigned al = bios_r8(s, X86_AL);
        if (al < 3) {
            bios_set_bda8(b, BDA_VGA_FLAGS,
                          (uint8_t)((bios_bda8(b, BDA_VGA_FLAGS) & ~0x90u) | LINES[al]));
            bios_set_r8(s, X86_AL, 0x12);
        }
        break;
    }
    case 0x31: case 0x32: case 0x33: case 0x35:
        bios_set_r8(s, X86_AL, 0x12);   /* accepted (the VGA's) */
        break;
    default:
        break;
    }
}

/* AH=13h: write a string at DH, DL; AL bit 0 moves the cursor, bit 1 means
 * the string has attributes. */
static void f_write_string(Bios *b, X86State *s)
{
    unsigned page = bios_r8(s, X86_BH) & 7, flags = bios_r8(s, X86_AL), row, col, i;
    uint32_t text = bios_linear(s->seg[X86_ES].selector, bios_r16(s, X86_EBP));
    unsigned count = bios_r16(s, X86_ECX);
    cursor_get(b, page, &row, &col);
    cursor_set(b, page, bios_r8(s, X86_DH), bios_r8(s, X86_DL));
    for (i = 0; i < count; i++) {
        unsigned ch = x86_cpu_peek8(b->cpu, text++);
        int attr = (int)bios_r8(s, X86_BL);
        if (flags & 2) {
            attr = x86_cpu_peek8(b->cpu, text++);
        }
        teletype(b, page, ch, ch == 7 || ch == 8 || ch == 10 || ch == 13 ? -1 : attr);
    }
    if (!(flags & 1)) {
        cursor_set(b, page, row, col);
    }
}

/* AH=1Ah: display combination: VGA with a color (or mono) display. */
static void f_combination(Bios *b, X86State *s)
{
    if (bios_r8(s, X86_AL) == 0) {
        bios_set_r16(s, X86_EBX, bios_bda16(b, BDA_CRTC_PORT) == 0x3B4 ? 0x0007 : 0x0008);
    }
    bios_set_r8(s, X86_AL, 0x1A);
}

/* The current mode's scan lines as AH=1Bh gives them: 0 200, 1 350, 2
 * 400, 3 480. */
static uint8_t scan_lines_code(const Bios *b)
{
    const BiosVideoMode *vm = current_mode(b);
    unsigned lines = vm != NULL && b->vbe_mode == 0 ? vm->rows * vm->char_height : 400u;
    return lines <= 200 ? 0 : lines <= 350 ? 1 : lines <= 400 ? 2 : 3;
}

/* AH=1Bh: functionality and state, 64 bytes at ES:DI. */
static void f_state(Bios *b, X86State *s)
{
    uint32_t at = bios_linear(s->seg[X86_ES].selector, bios_r16(s, X86_EDI));
    uint8_t info[64];
    unsigned i;
    memset(info, 0, sizeof(info));
    info[0] = (uint8_t)BIOS_VIDEO_FUNCTIONALITY;
    info[1] = (uint8_t)(BIOS_VIDEO_FUNCTIONALITY >> 8);
    info[3] = (uint8_t)(BIOS_SEG >> 8);
    info[4] = bios_bda8(b, BDA_VIDEO_MODE);
    for (i = 0; i < 0x1D; i++) {
        info[5 + i] = bios_bda8(b, BDA_COLUMNS + i);   /* columns .. palette (4Ah-66h) */
    }
    info[0x22] = (uint8_t)rows(b);
    info[0x23] = (uint8_t)bios_bda16(b, BDA_CHAR_HEIGHT);
    info[0x25] = 0x08;      /* display combination: VGA color */
    info[0x27] = 16;        /* colors */
    info[0x29] = 8;         /* pages */
    info[0x2A] = scan_lines_code(b);
    info[0x31] = 3;         /* 256 KB */
    for (i = 0; i < sizeof(info); i++) {
        x86_cpu_poke8(b->cpu, at + i, info[i]);
    }
    bios_set_r8(s, X86_AL, 0x1B);
}

/* INT 10h's functions and the adapters whose BIOS has them: the CGA's
 * (the AT's) up to 0Fh and 13h, the EGA's also 10h-12h, the VGA's also
 * 1Ah and 1Bh, the SVGA's also VBE (4Fh, bios_vbe.c). */
typedef struct VideoService {
    VideoFn fn;
    uint8_t adapters;   /* ON_* */
} VideoService;

#define ALL (ON_VGA | ON_EGA | ON_CGA | ON_SVGA | ON_MDA | ON_HERCULES)
#define EGA_VGA (ON_VGA | ON_EGA | ON_SVGA)
#define VGA (ON_VGA | ON_SVGA)

static const VideoService VIDEO[0x50] = {
    [0x00] = { f_set_mode, ALL },        [0x01] = { f_cursor_shape, ALL },
    [0x02] = { f_cursor_set, ALL },      [0x03] = { f_cursor_get, ALL },
    [0x04] = { f_light_pen, ALL },       [0x05] = { f_select_page, ALL },
    [0x06] = { f_scroll, ALL },          [0x07] = { f_scroll, ALL },
    [0x08] = { f_read_cell, ALL },       [0x09] = { f_write_cells, ALL },
    [0x0A] = { f_write_cells, ALL },     [0x0B] = { f_cga_palette, ALL },
    [0x0C] = { f_write_pixel, ALL },     [0x0D] = { f_read_pixel, ALL },
    [0x0E] = { f_teletype, ALL },        [0x0F] = { f_get_mode, ALL },
    [0x10] = { f_palette, EGA_VGA },     [0x11] = { f_font, EGA_VGA },
    [0x12] = { f_alternate, EGA_VGA },   [0x13] = { f_write_string, ALL },
    [0x1A] = { f_combination, VGA },     [0x1B] = { f_state, VGA },
    [0x4F] = { bios_vbe, ON_SVGA },
};

BiosResult bios_int10(Bios *b, X86State *s, bool again)
{
    unsigned ah = bios_r8(s, X86_AH);
    CORE_UNUSED(again);
    if (ah < CORE_ARRAY_COUNT(VIDEO) && (VIDEO[ah].adapters & (1u << adapter(b)))) {
        VIDEO[ah].fn(b, s);
    }
    return BIOS_DONE;
}
