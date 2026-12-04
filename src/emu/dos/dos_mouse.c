/*
 * emu/dos/dos_mouse.c - The mouse driver: INT 33h, as MOUSE.COM resident
 * from the start (D-049 step 2).
 *
 * Installed at boot when the BIOS has a pointing device: it takes the
 * device as a driver does through INT 15h AH=C2h (packages of 3 bytes, its
 * handler, enabled), and the BIOS calls it with each packet from IRQ 12.
 * A packet moves the position by the mickeys over the mickey-per-8-pixels
 * ratio, within the ranges set, counts presses and releases, redraws the
 * cursor, and calls the program's event handler (AX=0Ch, 14h) when one of
 * its conditions happened, with AX the conditions, BX the buttons, CX and
 * DX the position, SI and DI the motion counters, DS the driver's.
 *
 * Positions are in the virtual screen of Microsoft's driver: 640 wide (8
 * per column in VBE's 132 columns), as high as the mode (text: 8 per
 * cell, 16 per cell across in 40 columns,
 * so positions are multiples of the cell; modes 0Dh and 13h: 2 per pixel
 * across).
 *
 * The cursor: in text modes the software cursor (the cell's character and
 * attribute ANDed with the screen mask, XORed with the cursor mask); in
 * graphics modes (4-6, 0Dh-13h) the 16x16 masks at the hot spot, white
 * XORed (color 15, 3 or 1). It is drawn into the screen's memory
 * directly (the planes in 0Dh-13h; pc_video_poke in text and the CGA's
 * modes, on any adapter), as a driver that leaves the program's graphics
 * registers alone, and what was under it is put back when it moves or
 * hides (not after a mode change).
 *
 * Functions: 00h-0Ch, 0Fh, 10h (hides while the cursor is in the area),
 * 13h, 14h, 15h-17h (state), 1Ah-1Eh, 1Fh, 20h, 21h, 24h, 26h, 2Ah.
 * Limits: no acceleration (the double speed threshold is kept, not
 * applied); the hardware text cursor (AX=0Ah BX=1) is drawn as the
 * software one; no light pen emulation (0Dh, 0Eh).
 */
#include "emu/dos/dos_internal.h"

#include <string.h>

enum { KIND_NONE, KIND_TEXT, KIND_PLANAR, KIND_256, KIND_CGA };

/* Where and how the cursor is drawn in the current mode. */
typedef struct Geometry {
    unsigned kind;
    int      width, height;   /* virtual screen */
    int      shift;           /* virtual to pixels across */
    int      cell_w;          /* text: virtual units per cell across */
    unsigned bytes_per_line;  /* graphics: bytes of a line (planar) or pixels (256) */
    unsigned bits;            /* the CGA's modes: bits a pixel */
    unsigned columns;
    uint32_t base;            /* the page's start */
} Geometry;

static const uint16_t ARROW_SCREEN[16] = {
    0x3FFF, 0x1FFF, 0x0FFF, 0x07FF, 0x03FF, 0x01FF, 0x00FF, 0x007F,
    0x003F, 0x001F, 0x01FF, 0x10FF, 0x30FF, 0xF87F, 0xF87F, 0xFC3F,
};
static const uint16_t ARROW_CURSOR[16] = {
    0x0000, 0x4000, 0x6000, 0x7000, 0x7800, 0x7C00, 0x7E00, 0x7F00,
    0x7F80, 0x7C00, 0x6C00, 0x4600, 0x0600, 0x0300, 0x0300, 0x0000,
};

static void geometry(const Dos *d, Geometry *g)
{
    static const struct { uint8_t mode, kind, shift, bits; uint16_t height; } GRAPHICS[] = {
        { 0x04, KIND_CGA, 1, 2, 200 },    { 0x05, KIND_CGA, 1, 2, 200 },
        { 0x06, KIND_CGA, 0, 1, 200 },    { 0x0D, KIND_PLANAR, 1, 4, 200 },
        { 0x0E, KIND_PLANAR, 0, 4, 200 }, { 0x0F, KIND_PLANAR, 0, 4, 350 },
        { 0x10, KIND_PLANAR, 0, 4, 350 },
        { 0x11, KIND_PLANAR, 0, 4, 480 }, { 0x12, KIND_PLANAR, 0, 4, 480 },
        { 0x13, KIND_256, 1, 8, 200 },
    };
    unsigned mode = dos_peek8(d, 0x449), i;
    PcVideoText text;
    memset(g, 0, sizeof(*g));
    g->columns = dos_peek16(d, 0x44A);
    g->base = dos_peek16(d, 0x44E);
    g->width = 640;
    if (mode <= 3 || mode == 7 || pc_video_text(d->m, &text)) {   /* and VBE's text */
        g->kind = KIND_TEXT;
        if (g->columns > 80) {
            g->width = (int)g->columns * 8;
        }
        g->cell_w = g->columns != 0 ? g->width / (int)g->columns : 8;
        g->height = (dos_peek8(d, 0x484) + 1) * 8;
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(GRAPHICS); i++) {
        if (GRAPHICS[i].mode == mode) {
            g->kind = GRAPHICS[i].kind;
            g->shift = GRAPHICS[i].shift;
            g->height = GRAPHICS[i].height;
            g->bits = GRAPHICS[i].bits;
            g->bytes_per_line = g->kind == KIND_256 ? 320u : g->columns;
            return;
        }
    }
    g->kind = KIND_NONE;
    g->height = 200;
}

/* ---- Pixels and cells, in the planes --------------------------------------- */

/* The CGA's modes: where pixel x, y is in B8000h's interleaved scan
 * lines, the shift of its bits and their mask. */
static uint32_t cga_pixel(const Geometry *g, int x, int y, unsigned *shift, unsigned *mask)
{
    unsigned bit = (unsigned)x * g->bits;
    *shift = 8 - g->bits - bit % 8;
    *mask = (1u << g->bits) - 1;
    return 0xB8000u + ((unsigned)y & 1) * 0x2000u + ((unsigned)y >> 1) * 80u + bit / 8;
}

static unsigned get_pixel(Dos *d, const Geometry *g, int x, int y)
{
    PcVga *v = &d->m->vga;
    if (g->kind == KIND_CGA) {
        unsigned shift, mask;
        uint32_t at = cga_pixel(g, x, y, &shift, &mask);
        return (pc_video_peek(d->m, at) >> shift) & mask;
    }
    if (g->kind == KIND_256) {
        uint32_t n = g->base + (uint32_t)y * 320u + (uint32_t)x;
        return pc_vga_plane(v, n & 3, n & ~3u);
    } else {
        uint32_t at = g->base + (uint32_t)y * g->bytes_per_line + (uint32_t)x / 8u;
        unsigned bit = 7 - ((unsigned)x & 7), p, c = 0;
        for (p = 0; p < 4; p++) {
            c |= ((pc_vga_plane(v, p, at) >> bit) & 1u) << p;
        }
        return c;
    }
}

static void set_pixel(Dos *d, const Geometry *g, int x, int y, unsigned c)
{
    PcVga *v = &d->m->vga;
    if (g->kind == KIND_CGA) {
        unsigned shift, mask;
        uint32_t at = cga_pixel(g, x, y, &shift, &mask);
        uint8_t old = pc_video_peek(d->m, at);
        pc_video_poke(d->m, at, (uint8_t)((old & ~(mask << shift)) | (c & mask) << shift));
        return;
    }
    if (g->kind == KIND_256) {
        uint32_t n = g->base + (uint32_t)y * 320u + (uint32_t)x;
        pc_vga_set_plane(v, n & 3, n & ~3u, (uint8_t)c);
    } else {
        uint32_t at = g->base + (uint32_t)y * g->bytes_per_line + (uint32_t)x / 8u;
        uint8_t bit = (uint8_t)(0x80u >> ((unsigned)x & 7));
        unsigned p;
        for (p = 0; p < 4; p++) {
            uint8_t old = pc_vga_plane(v, p, at);
            pc_vga_set_plane(v, p, at, (uint8_t)((c >> p) & 1 ? old | bit : old & ~bit));
        }
    }
}

/* A text cell's character and attribute, `at` bytes into text memory
 * (B0000h in mode 7, else B8000h). */
static uint32_t text_address(Dos *d, uint32_t at)
{
    return (dos_peek8(d, 0x449) == 7 ? 0xB0000u : 0xB8000u) + at;
}

static uint16_t get_cell(Dos *d, uint32_t at)
{
    return (uint16_t)(pc_video_peek(d->m, text_address(d, at)) |
                      pc_video_peek(d->m, text_address(d, at + 1)) << 8);
}

static void set_cell(Dos *d, uint32_t at, uint16_t cell)
{
    pc_video_poke(d->m, text_address(d, at), (uint8_t)cell);
    pc_video_poke(d->m, text_address(d, at + 1), (uint8_t)(cell >> 8));
}

/* ---- The cursor ------------------------------------------------------------------ */

static void erase(Dos *d)
{
    DosMouse *ms = &d->mouse;
    Geometry g;
    int r, c, i = 0;
    if (!ms->drawn) {
        return;
    }
    ms->drawn = false;
    geometry(d, &g);
    if (dos_peek8(d, 0x449) != ms->drawn_mode || g.base != ms->drawn_base) {
        return;   /* the screen it was drawn on is gone */
    }
    g.base = ms->drawn_base;
    if (g.kind == KIND_TEXT) {
        set_cell(d, (uint32_t)ms->drawn_y, ms->under_cell);
        return;
    }
    for (r = 0; r < 16; r++) {
        for (c = 0; c < 16; c++, i++) {
            int x = ms->drawn_x + c, y = ms->drawn_y + r;
            if (x >= 0 && y >= 0 && x < (g.width >> g.shift) && y < g.height) {
                set_pixel(d, &g, x, y, ms->under[i]);
            }
        }
    }
}

static void draw(Dos *d)
{
    DosMouse *ms = &d->mouse;
    Geometry g;
    int r, c, i = 0;
    if (ms->drawn || ms->shown < 0 || !ms->enabled) {
        return;
    }
    geometry(d, &g);
    if (g.kind == KIND_NONE) {
        return;
    }
    ms->drawn = true;
    ms->drawn_mode = dos_peek8(d, 0x449);
    ms->drawn_base = g.base;
    if (g.kind == KIND_TEXT) {
        uint32_t at = g.base + ((uint32_t)(ms->y / 8) * g.columns +
                                (uint32_t)(ms->x / g.cell_w)) * 2u;
        ms->drawn_y = (int)at;   /* the cell's address */
        ms->under_cell = get_cell(d, at);
        set_cell(d, at, (uint16_t)((ms->under_cell & ms->text_and) ^ ms->text_xor));
        return;
    }
    ms->drawn_x = (ms->x >> g.shift) - ms->hot_x;
    ms->drawn_y = ms->y - ms->hot_y;
    for (r = 0; r < 16; r++) {
        for (c = 0; c < 16; c++, i++) {
            int x = ms->drawn_x + c, y = ms->drawn_y + r;
            unsigned bit = 0x8000u >> c, p;
            if (x < 0 || y < 0 || x >= (g.width >> g.shift) || y >= g.height) {
                continue;
            }
            p = get_pixel(d, &g, x, y);
            ms->under[i] = (uint8_t)p;
            p &= (ms->screen_mask[r] & bit) ? 0xFFu : 0x00u;
            p ^= (ms->cursor_mask[r] & bit) ? 0x0Fu : 0x00u;   /* white, in the bits there are */
            set_pixel(d, &g, x, y, p);
        }
    }
}

static void redraw(Dos *d)
{
    erase(d);
    draw(d);
}

/* ---- State ---------------------------------------------------------------------- */

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* The position as reported: whole cells in text, whole pixels in modes
 * with 2 virtual units per pixel. */
static void reported(const Dos *d, int *x, int *y)
{
    Geometry g;
    geometry(d, &g);
    *x = d->mouse.x;
    *y = d->mouse.y;
    if (g.kind == KIND_TEXT) {
        *x -= *x % g.cell_w;
        *y -= *y % 8;
    } else {
        *x &= ~((1 << g.shift) - 1);
    }
}

/* AX=00h and 21h: the defaults for the current mode, hidden. */
static void reset(Dos *d)
{
    DosMouse *ms = &d->mouse;
    Geometry g;
    erase(d);
    geometry(d, &g);
    ms->min_x = ms->min_y = 0;
    ms->max_x = g.width - (g.kind == KIND_TEXT ? g.cell_w : 1 << g.shift);
    ms->max_y = g.height - (g.kind == KIND_TEXT ? 8 : 1);
    ms->x = g.width / 2;    /* the centre */
    ms->y = g.height / 2;
    ms->rem_x = ms->rem_y = 0;
    ms->mickey_x = ms->mickey_y = 0;
    ms->ratio_x = 8;
    ms->ratio_y = 16;
    ms->threshold = 64;
    ms->shown = -1;
    memcpy(ms->screen_mask, ARROW_SCREEN, sizeof(ARROW_SCREEN));
    memcpy(ms->cursor_mask, ARROW_CURSOR, sizeof(ARROW_CURSOR));
    ms->hot_x = ms->hot_y = 0;
    ms->text_and = 0x77FF;
    ms->text_xor = 0x7700;
    ms->event_mask = 0;
    ms->page = 0;
    memset(ms->button, 0, sizeof(ms->button));
}

void dos_mouse_install(Dos *d)
{
    DosMouse *ms = &d->mouse;
    memset(ms, 0, sizeof(*ms));
    if (!bios_mouse_attach(d->bios, BIOS_SEG, DR_MOUSE_PACKET)) {
        return;
    }
    ms->installed = true;
    ms->enabled = true;
    ms->sens_x = ms->sens_y = ms->sens_double = 50;
    reset(d);
    dos_poke16(d, 0x33 * 4u, DR_MOUSE_INT);
    dos_poke16(d, 0x33 * 4u + 2, BIOS_SEG);
}

/* ---- Packets ----------------------------------------------------------------------- */

static int moved(int *rem, int mickeys, int ratio)
{
    int step;
    *rem += mickeys * 8;
    step = *rem / ratio;
    *rem -= step * ratio;
    return step;
}

void dos_mouse_packet(Dos *d)
{
    static const uint8_t PRESS[3] = { 0x02, 0x08, 0x20 };
    DosMouse *ms = &d->mouse;
    X86State *s = x86_cpu_state(d->cpu);
    uint32_t frame = dos_linear(s->seg[X86_SS].selector, x86_reg16(s->regs, X86_EBP));
    unsigned status = dos_peek8(d, frame + 12), buttons = status & 7, conditions = 0, i;
    int dx = dos_peek8(d, frame + 10) - ((status & 0x10) ? 256 : 0);
    int dy = -(dos_peek8(d, frame + 8) - ((status & 0x20) ? 256 : 0));
    s->eflags |= X86_FLAG_ZF;   /* no call unless asked below */
    if (!ms->installed || !ms->enabled) {
        return;
    }
    if (status & 0xC0) {
        dx = dy = 0;   /* overflow: the movement is lost */
    }
    if (dx != 0 || dy != 0) {
        ms->mickey_x += dx;
        ms->mickey_y += dy;
        ms->x = clamp(ms->x + moved(&ms->rem_x, dx, ms->ratio_x), ms->min_x, ms->max_x);
        ms->y = clamp(ms->y + moved(&ms->rem_y, dy, ms->ratio_y), ms->min_y, ms->max_y);
        conditions |= 0x01;
    }
    for (i = 0; i < 3; i++) {
        unsigned bit = 1u << i;
        int x, y;
        if ((buttons ^ ms->buttons) & bit) {
            DosMouseButton *b = &ms->button[i];
            reported(d, &x, &y);
            if (buttons & bit) {
                b->presses++;
                b->press_x = (uint16_t)x;
                b->press_y = (uint16_t)y;
                conditions |= PRESS[i];
            } else {
                b->releases++;
                b->release_x = (uint16_t)x;
                b->release_y = (uint16_t)y;
                conditions |= PRESS[i] << 1;
            }
        }
    }
    ms->buttons = buttons;
    if (conditions & 0x01) {
        redraw(d);
    }
    if ((conditions & ms->event_mask) && (ms->event_seg != 0 || ms->event_off != 0)) {
        int x, y;
        reported(d, &x, &y);
        x86_set_reg16(s->regs, X86_EAX, conditions);
        x86_set_reg16(s->regs, X86_EBX, buttons);
        x86_set_reg16(s->regs, X86_ECX, (unsigned)x);
        x86_set_reg16(s->regs, X86_EDX, (unsigned)y);
        x86_set_reg16(s->regs, X86_ESI, (unsigned)ms->mickey_x);
        x86_set_reg16(s->regs, X86_EDI, (unsigned)ms->mickey_y);
        dos_poke16(d, dos_linear(DOS_SEG, DG_MOUSE_EVENT), ms->event_off);
        dos_poke16(d, dos_linear(DOS_SEG, DG_MOUSE_EVENT + 2), ms->event_seg);
        x86_cpu_load_segment(d->cpu, X86_DS, DOS_SEG);
        s->eflags &= ~X86_FLAG_ZF;
    }
}

bool dos_mouse_shown(const Dos *d)
{
    return d != NULL && d->mouse.drawn;
}

/* ---- INT 33h ------------------------------------------------------------------------ */

typedef void (*MouseFn)(Dos *d, X86State *s);

static unsigned r16(const X86State *s, unsigned r)
{
    return x86_reg16(s->regs, r);
}

static void set16(X86State *s, unsigned r, unsigned v)
{
    x86_set_reg16(s->regs, r, v);
}

static void f_reset(Dos *d, X86State *s)
{
    reset(d);
    set16(s, X86_EAX, 0xFFFF);
    set16(s, X86_EBX, 3);   /* buttons */
}

static void f_show(Dos *d, X86State *s)
{
    CORE_UNUSED(s);
    if (d->mouse.shown < 0 && ++d->mouse.shown == 0) {
        draw(d);
    }
}

static void f_hide(Dos *d, X86State *s)
{
    CORE_UNUSED(s);
    if (d->mouse.shown-- == 0) {
        erase(d);
    }
}

static void f_get(Dos *d, X86State *s)
{
    int x, y;
    reported(d, &x, &y);
    set16(s, X86_EBX, d->mouse.buttons);
    set16(s, X86_ECX, (unsigned)x);
    set16(s, X86_EDX, (unsigned)y);
}

static void f_set(Dos *d, X86State *s)
{
    DosMouse *ms = &d->mouse;
    ms->x = clamp((int16_t)r16(s, X86_ECX), ms->min_x, ms->max_x);
    ms->y = clamp((int16_t)r16(s, X86_EDX), ms->min_y, ms->max_y);
    redraw(d);
}

/* AX=05h and 06h: a button's presses or releases since the last call. */
static void button_info(Dos *d, X86State *s, bool press)
{
    unsigned i = r16(s, X86_EBX);
    DosMouseButton *b;
    set16(s, X86_EAX, d->mouse.buttons);
    if (i > 2) {
        set16(s, X86_EBX, 0);
        return;
    }
    b = &d->mouse.button[i];
    set16(s, X86_EBX, press ? b->presses : b->releases);
    set16(s, X86_ECX, press ? b->press_x : b->release_x);
    set16(s, X86_EDX, press ? b->press_y : b->release_y);
    if (press) {
        b->presses = 0;
    } else {
        b->releases = 0;
    }
}

static void f_presses(Dos *d, X86State *s)
{
    button_info(d, s, true);
}

static void f_releases(Dos *d, X86State *s)
{
    button_info(d, s, false);
}

static void range(Dos *d, X86State *s, int *lo, int *hi, int *pos)
{
    int a = (int16_t)r16(s, X86_ECX), b = (int16_t)r16(s, X86_EDX);
    *lo = a < b ? a : b;
    *hi = a < b ? b : a;
    *pos = clamp(*pos, *lo, *hi);
    redraw(d);
}

static void f_range_x(Dos *d, X86State *s)
{
    range(d, s, &d->mouse.min_x, &d->mouse.max_x, &d->mouse.x);
}

static void f_range_y(Dos *d, X86State *s)
{
    range(d, s, &d->mouse.min_y, &d->mouse.max_y, &d->mouse.y);
}

static void f_graphics_cursor(Dos *d, X86State *s)
{
    DosMouse *ms = &d->mouse;
    uint32_t at = dos_linear(s->seg[X86_ES].selector, r16(s, X86_EDX));
    unsigned i;
    erase(d);
    ms->hot_x = (int16_t)r16(s, X86_EBX);
    ms->hot_y = (int16_t)r16(s, X86_ECX);
    for (i = 0; i < 16; i++) {
        ms->screen_mask[i] = dos_peek16(d, at + i * 2);
        ms->cursor_mask[i] = dos_peek16(d, at + 32 + i * 2);
    }
    draw(d);
}

static void f_text_cursor(Dos *d, X86State *s)
{
    erase(d);
    if (r16(s, X86_EBX) == 0) {
        d->mouse.text_and = (uint16_t)r16(s, X86_ECX);
        d->mouse.text_xor = (uint16_t)r16(s, X86_EDX);
    } else {
        d->mouse.text_and = 0x77FF;   /* the hardware cursor: shown as the software one */
        d->mouse.text_xor = 0x7700;
    }
    draw(d);
}

static void f_motion(Dos *d, X86State *s)
{
    set16(s, X86_ECX, (unsigned)d->mouse.mickey_x);
    set16(s, X86_EDX, (unsigned)d->mouse.mickey_y);
    d->mouse.mickey_x = d->mouse.mickey_y = 0;
}

static void f_handler(Dos *d, X86State *s)
{
    d->mouse.event_mask = (uint16_t)r16(s, X86_ECX);
    d->mouse.event_seg = s->seg[X86_ES].selector;
    d->mouse.event_off = (uint16_t)r16(s, X86_EDX);
}

static void f_ratio(Dos *d, X86State *s)
{
    unsigned x = r16(s, X86_ECX), y = r16(s, X86_EDX);
    d->mouse.ratio_x = x > 0 && x < 0x8000 ? (int)x : 1;
    d->mouse.ratio_y = y > 0 && y < 0x8000 ? (int)y : 1;
}

/* AX=10h: hidden while in the area (until shown again). */
static void f_exclusion(Dos *d, X86State *s)
{
    DosMouse *ms = &d->mouse;
    int left = (int16_t)r16(s, X86_ECX), top = (int16_t)r16(s, X86_EDX);
    int right = (int16_t)r16(s, X86_ESI), bottom = (int16_t)r16(s, X86_EDI);
    if (ms->shown == 0 && ms->x >= left && ms->x <= right && ms->y >= top && ms->y <= bottom) {
        f_hide(d, s);
    }
}

static void f_threshold(Dos *d, X86State *s)
{
    d->mouse.threshold = (uint16_t)r16(s, X86_EDX);
}

static void f_swap_handler(Dos *d, X86State *s)
{
    DosMouse *ms = &d->mouse;
    uint16_t mask = ms->event_mask, seg = ms->event_seg, off = ms->event_off;
    f_handler(d, s);
    set16(s, X86_ECX, mask);
    set16(s, X86_EDX, off);
    x86_cpu_load_segment(d->cpu, X86_ES, seg);
}

static void f_state_size(Dos *d, X86State *s)
{
    CORE_UNUSED(d);
    set16(s, X86_EBX, sizeof(DosMouse));
}

static void f_save(Dos *d, X86State *s)
{
    dos_write_guest(d, dos_linear(s->seg[X86_ES].selector, r16(s, X86_EDX)), &d->mouse,
                    sizeof(DosMouse));
}

static void f_restore(Dos *d, X86State *s)
{
    DosMouse saved;
    erase(d);
    dos_read_guest(d, dos_linear(s->seg[X86_ES].selector, r16(s, X86_EDX)), &saved,
                   sizeof(saved));
    saved.installed = d->mouse.installed;
    saved.drawn = false;
    d->mouse = saved;
    draw(d);
}

static void f_set_sensitivity(Dos *d, X86State *s)
{
    d->mouse.sens_x = (uint16_t)r16(s, X86_EBX);
    d->mouse.sens_y = (uint16_t)r16(s, X86_ECX);
    d->mouse.sens_double = (uint16_t)r16(s, X86_EDX);
}

static void f_get_sensitivity(Dos *d, X86State *s)
{
    set16(s, X86_EBX, d->mouse.sens_x);
    set16(s, X86_ECX, d->mouse.sens_y);
    set16(s, X86_EDX, d->mouse.sens_double);
}

static void f_ignore(Dos *d, X86State *s)
{
    CORE_UNUSED(d);
    CORE_UNUSED(s);
}

static void f_set_page(Dos *d, X86State *s)
{
    erase(d);
    d->mouse.page = r16(s, X86_EBX);
    draw(d);
}

static void f_get_page(Dos *d, X86State *s)
{
    set16(s, X86_EBX, d->mouse.page);
}

static void f_disable(Dos *d, X86State *s)
{
    erase(d);
    d->mouse.enabled = false;
    set16(s, X86_EAX, 0x001F);
    set16(s, X86_EBX, 0);   /* the INT 33h before the driver: none */
    x86_cpu_load_segment(d->cpu, X86_ES, 0);
}

static void f_enable(Dos *d, X86State *s)
{
    d->mouse.enabled = true;
    set16(s, X86_EAX, 0x0020);
    draw(d);
}

static void f_info(Dos *d, X86State *s)
{
    CORE_UNUSED(d);
    set16(s, X86_EBX, 0x0626);   /* version 6.26 */
    set16(s, X86_ECX, 0x0400);   /* PS/2, no IRQ of its own */
}

static void f_maximum(Dos *d, X86State *s)
{
    Geometry g;
    geometry(d, &g);
    set16(s, X86_EBX, d->mouse.enabled ? 0 : 0xFFFF);
    set16(s, X86_ECX, (unsigned)(g.width - 1));
    set16(s, X86_EDX, (unsigned)(g.height - 1));
}

static void f_cursor_info(Dos *d, X86State *s)
{
    set16(s, X86_EAX, (unsigned)d->mouse.shown);
    set16(s, X86_EBX, (unsigned)d->mouse.hot_x);
    set16(s, X86_ECX, (unsigned)d->mouse.hot_y);
    set16(s, X86_EDX, 4);   /* PS/2 */
}

static const MouseFn FUNCTIONS[0x2B] = {
    [0x00] = f_reset,           [0x01] = f_show,            [0x02] = f_hide,
    [0x03] = f_get,             [0x04] = f_set,             [0x05] = f_presses,
    [0x06] = f_releases,        [0x07] = f_range_x,         [0x08] = f_range_y,
    [0x09] = f_graphics_cursor, [0x0A] = f_text_cursor,     [0x0B] = f_motion,
    [0x0C] = f_handler,         [0x0F] = f_ratio,           [0x10] = f_exclusion,
    [0x13] = f_threshold,       [0x14] = f_swap_handler,    [0x15] = f_state_size,
    [0x16] = f_save,            [0x17] = f_restore,         [0x1A] = f_set_sensitivity,
    [0x1B] = f_get_sensitivity, [0x1C] = f_ignore,          [0x1D] = f_set_page,
    [0x1E] = f_get_page,        [0x1F] = f_disable,         [0x20] = f_enable,
    [0x21] = f_reset,           [0x24] = f_info,            [0x26] = f_maximum,
    [0x2A] = f_cursor_info,
};

void dos_mouse_int33(Dos *d)
{
    X86State *s = x86_cpu_state(d->cpu);
    unsigned ax = r16(s, X86_EAX);
    if (ax < CORE_ARRAY_COUNT(FUNCTIONS) && FUNCTIONS[ax] != NULL && d->mouse.installed) {
        FUNCTIONS[ax](d, s);
    }
}
