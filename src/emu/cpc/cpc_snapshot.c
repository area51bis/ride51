/*
 * emu/cpc/cpc_snapshot.c - SNA snapshots (see cpc_snapshot.h).
 */
#include "emu/cpc/cpc_snapshot.h"

#include "core/alloc.h"
#include "fileformat/cpc/fmt_cpc_sna.h"

#include <string.h>

#define FLAG_VSYNC  0x01u
#define FLAG_HSYNC  0x02u
#define FLAG_ADJUST 0x80u


static unsigned word_at(const uint8_t *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

static void put_word(uint8_t *p, unsigned value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

bool cpc_snapshot_model(const uint8_t *data, size_t size, const CpcModel **model, int *crtc,
                        CoreError *error)
{
    unsigned version, kb;
    if (size < CPC_SNAPSHOT_HEADER || memcmp(data, FMT_CPC_SNA_MAGIC, 8) != 0) {
        core_error_set(error, CORE_STATUS_PARSE_ERROR, "not an SNA snapshot");
        return false;
    }
    version = data[FMT_CPC_SNA_VERSION];
    kb = word_at(data + FMT_CPC_SNA_RAM_KB);
    if (version < 1 || version > 3 || (kb != 64 && kb != 128)) {
        core_error_set(error, CORE_STATUS_PARSE_ERROR,
                       kb == 0 ? "an SNA snapshot with its memory in chunks (not read)"
                               : "an SNA snapshot of a version or memory not known");
        return false;
    }
    if (version == 1) {
        *model = kb == 128 ? &cpc_model_6128 : &cpc_model_464;
    } else {
        unsigned i;
        const CpcModel *m;
        *model = NULL;
        for (i = 0; (m = cpc_model_at(i)) != NULL; i++) {
            if (m->snapshot_model == data[FMT_CPC_SNA_MODEL]) {
                *model = m;
            }
        }
        if (*model == NULL) {
            core_error_set(error, CORE_STATUS_UNSUPPORTED,
                           "a snapshot of a model not emulated (SNA model %u)",
                           data[FMT_CPC_SNA_MODEL]);
            return false;
        }
    }
    *crtc = version >= 3 && data[FMT_CPC_SNA_CRTC_TYPE] < CPC_CRTC_TYPES
                ? data[FMT_CPC_SNA_CRTC_TYPE]
                : -1;
    return true;
}

static void load_cpu(Z80 *z, const uint8_t *h)
{
    Z80Regs *r = &z->r;
    r->af.w = (uint16_t)word_at(h + FMT_CPC_SNA_AF);
    r->bc.w = (uint16_t)word_at(h + FMT_CPC_SNA_BC);
    r->de.w = (uint16_t)word_at(h + FMT_CPC_SNA_DE);
    r->hl.w = (uint16_t)word_at(h + FMT_CPC_SNA_HL);
    r->r = h[FMT_CPC_SNA_R];
    r->i = h[FMT_CPC_SNA_I];
    r->iff1 = h[FMT_CPC_SNA_IFF1] ? 1 : 0;
    r->iff2 = h[FMT_CPC_SNA_IFF2] ? 1 : 0;
    r->ix.w = (uint16_t)word_at(h + FMT_CPC_SNA_IX);
    r->iy.w = (uint16_t)word_at(h + FMT_CPC_SNA_IY);
    r->sp.w = (uint16_t)word_at(h + FMT_CPC_SNA_SP);
    r->pc.w = (uint16_t)word_at(h + FMT_CPC_SNA_PC);
    r->im = (uint8_t)(h[FMT_CPC_SNA_IM] & 3u);
    r->af2.w = (uint16_t)word_at(h + FMT_CPC_SNA_AF2);
    r->bc2.w = (uint16_t)word_at(h + FMT_CPC_SNA_BC2);
    r->de2.w = (uint16_t)word_at(h + FMT_CPC_SNA_DE2);
    r->hl2.w = (uint16_t)word_at(h + FMT_CPC_SNA_HL2);
    r->halted = false;
}

/* Version 3's CRTC counters; where it is in its row follows from them. */
static void load_crtc_counters(CpcCrtc *c, const uint8_t *h)
{
    unsigned flags = h[FMT_CPC_SNA_CRTC_FLAGS];
    c->ma = (uint16_t)(word_at(h + FMT_CPC_SNA_CRTC_MA) & 0x3FFFu);
    c->hcc = h[FMT_CPC_SNA_CRTC_HCC];
    c->vcc = (uint8_t)(h[FMT_CPC_SNA_CRTC_VCC] & 0x7Fu);
    c->vlc = (uint8_t)(h[FMT_CPC_SNA_CRTC_VLC] & 0x1Fu);
    c->ra = c->vlc;
    c->vtac = (uint8_t)(h[FMT_CPC_SNA_CRTC_VTAC] & 0x1Fu);
    c->hsync_count = (uint8_t)(h[FMT_CPC_SNA_CRTC_HSW] & 0x0Fu);
    c->vsync_count = (uint8_t)(h[FMT_CPC_SNA_CRTC_VSW] & 0x0Fu);
    c->vsync = c->vsync_on = (flags & FLAG_VSYNC) != 0;
    c->hsync = (flags & FLAG_HSYNC) != 0;
    c->adjusting = (flags & FLAG_ADJUST) != 0;
    c->hdisp = c->hcc < c->regs[1];
    c->vdisp = c->vcc < c->regs[6];
    /* VMA': the row's start, or the next row's once C0 passed R1 on its last raster */
    c->ma_row = (uint16_t)((c->ma - c->hcc) & 0x3FFFu);
    if (c->vlc == c->regs[9] && c->hcc > c->regs[1]) {
        c->ma_row = (uint16_t)((c->ma_row + c->regs[1]) & 0x3FFFu);
    }
}

CoreStatus cpc_snapshot_load(CpcMachine *m, const uint8_t *data, size_t size, CoreError *error)
{
    const CpcModel *model;
    const uint8_t *h = data;
    unsigned kb, i;
    int crtc;
    EmuTime now;
    if (!cpc_snapshot_model(data, size, &model, &crtc, error)) {
        return error != NULL ? error->code : CORE_STATUS_PARSE_ERROR;
    }
    kb = word_at(h + FMT_CPC_SNA_RAM_KB);
    if (kb > m->model->bank_count * 16u || size < CPC_SNAPSHOT_HEADER + kb * 1024u) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "the snapshot's %u KB of RAM are not all there, or are more "
                              "than the %s has", kb, m->model->name);
    }
    cpc_machine_reset(m);
    now = cpc_machine_now(m);
    memcpy(m->ram, data + CPC_SNAPSHOT_HEADER, kb * 1024u);
    load_cpu(&m->z, h);
    m->ga.pen = h[FMT_CPC_SNA_GA_PEN] < CPC_GA_BORDER ? h[FMT_CPC_SNA_GA_PEN]
                                                           : (uint8_t)CPC_GA_BORDER;
    for (i = 0; i <= CPC_GA_PENS; i++) {
        m->ga.ink[i] = (uint8_t)(h[FMT_CPC_SNA_GA_INKS + i] & 0x1Fu);
    }
    m->ga.mode_register = (uint8_t)(h[FMT_CPC_SNA_GA_MODE] & 0x0Fu);
    m->ga.mode = (uint8_t)(m->ga.mode_register & 3u);
    m->ram_config = (m->model->devices & CPC_DEVICE_RAM_BANKING)
                        ? (uint8_t)(h[FMT_CPC_SNA_GA_RAM] & 7u)
                                                                 : 0u;
    for (i = 0; i < CPC_CRTC_REGISTERS; i++) {
        cpc_crtc_select(&m->crtc, (uint8_t)i);
        cpc_crtc_write(&m->crtc, h[FMT_CPC_SNA_CRTC_REGS + i]);
    }
    cpc_crtc_select(&m->crtc, h[FMT_CPC_SNA_CRTC_SEL]);
    m->upper_rom = h[FMT_CPC_SNA_UPPER_ROM];
    m->ppi.control = h[FMT_CPC_SNA_PPI + 3];
    for (i = 0; i < 3; i++) {
        m->ppi.out[i] = h[FMT_CPC_SNA_PPI + i];
    }
    for (i = 0; i < 16; i++) {
        ay_set_reg(&m->ay, now, i, h[FMT_CPC_SNA_AY_REGS + i]);
    }
    ay_select(&m->ay, h[FMT_CPC_SNA_AY_SEL]);
    if (h[FMT_CPC_SNA_VERSION] >= 3) {
        load_crtc_counters(&m->crtc, h);
        m->ga.vsync_wait = (uint8_t)(h[FMT_CPC_SNA_GA_DELAY] & 3u);
        m->ga.counter = (uint8_t)(h[FMT_CPC_SNA_GA_COUNT] % 52u);
        m->ga.interrupt = h[FMT_CPC_SNA_INT] != 0;
    }
    m->ga.hsync = m->crtc.hsync;
    m->ga.vsync = m->crtc.vsync;
    m->ga.h06 = m->crtc.hsync_count;
    cpc_machine_state_changed(m);
    z80_set_int(&m->z, m->ga.interrupt);
    return CORE_STATUS_OK;
}

static void save_cpu(const Z80 *z, uint8_t *h)
{
    const Z80Regs *r = &z->r;
    put_word(h + FMT_CPC_SNA_AF, r->af.w);
    put_word(h + FMT_CPC_SNA_BC, r->bc.w);
    put_word(h + FMT_CPC_SNA_DE, r->de.w);
    put_word(h + FMT_CPC_SNA_HL, r->hl.w);
    h[FMT_CPC_SNA_R] = r->r;
    h[FMT_CPC_SNA_I] = r->i;
    h[FMT_CPC_SNA_IFF1] = r->iff1 ? 1u : 0u;
    h[FMT_CPC_SNA_IFF2] = r->iff2 ? 1u : 0u;
    put_word(h + FMT_CPC_SNA_IX, r->ix.w);
    put_word(h + FMT_CPC_SNA_IY, r->iy.w);
    put_word(h + FMT_CPC_SNA_SP, r->sp.w);
    put_word(h + FMT_CPC_SNA_PC, r->pc.w);   /* on a HALT, the HALT: it waits again */
    h[FMT_CPC_SNA_IM] = r->im;
    put_word(h + FMT_CPC_SNA_AF2, r->af2.w);
    put_word(h + FMT_CPC_SNA_BC2, r->bc2.w);
    put_word(h + FMT_CPC_SNA_DE2, r->de2.w);
    put_word(h + FMT_CPC_SNA_HL2, r->hl2.w);
}

void cpc_snapshot_save(const CpcMachine *m, uint8_t **out, size_t *size)
{
    unsigned kb = m->model->bank_count * 16u, i;
    const CpcCrtc *c = &m->crtc;
    uint8_t *h;
    *size = CPC_SNAPSHOT_HEADER + kb * 1024u;
    h = (uint8_t *)core_alloc_zero(*size);
    memcpy(h, FMT_CPC_SNA_MAGIC, 8);
    h[FMT_CPC_SNA_VERSION] = 3;
    save_cpu(&m->z, h);
    h[FMT_CPC_SNA_GA_PEN] = m->ga.pen;
    for (i = 0; i <= CPC_GA_PENS; i++) {
        h[FMT_CPC_SNA_GA_INKS + i] = m->ga.ink[i];
    }
    h[FMT_CPC_SNA_GA_MODE] = m->ga.mode_register;
    h[FMT_CPC_SNA_GA_RAM] = m->ram_config;
    h[FMT_CPC_SNA_CRTC_SEL] = c->selected;
    memcpy(h + FMT_CPC_SNA_CRTC_REGS, c->regs, CPC_CRTC_REGISTERS);
    h[FMT_CPC_SNA_UPPER_ROM] = m->upper_rom;
    memcpy(h + FMT_CPC_SNA_PPI, m->ppi.out, 3);
    h[FMT_CPC_SNA_PPI + 3] = m->ppi.control;
    h[FMT_CPC_SNA_AY_SEL] = m->ay.selected;
    for (i = 0; i < 16; i++) {
        h[FMT_CPC_SNA_AY_REGS + i] = ay_reg(&m->ay, i);
    }
    put_word(h + FMT_CPC_SNA_RAM_KB, kb);
    h[FMT_CPC_SNA_MODEL] = m->model->snapshot_model;
    h[FMT_CPC_SNA_CRTC_TYPE] = c->type;
    put_word(h + FMT_CPC_SNA_CRTC_MA, c->ma);
    h[FMT_CPC_SNA_CRTC_HCC] = c->hcc;
    h[FMT_CPC_SNA_CRTC_VCC] = c->vcc;
    h[FMT_CPC_SNA_CRTC_VLC] = c->vlc;
    h[FMT_CPC_SNA_CRTC_VTAC] = c->vtac;
    h[FMT_CPC_SNA_CRTC_HSW] = c->hsync_count;
    h[FMT_CPC_SNA_CRTC_VSW] = c->vsync_count;
    h[FMT_CPC_SNA_CRTC_FLAGS] = (uint8_t)((c->vsync ? FLAG_VSYNC : 0u) |
                                          (c->hsync ? FLAG_HSYNC : 0u) |
                                  (c->adjusting ? FLAG_ADJUST : 0u));
    h[FMT_CPC_SNA_GA_DELAY] = m->ga.vsync_wait;
    h[FMT_CPC_SNA_GA_COUNT] = m->ga.counter;
    h[FMT_CPC_SNA_INT] = m->ga.interrupt ? 1u : 0u;
    memcpy(h + CPC_SNAPSHOT_HEADER, m->ram, kb * 1024u);
    *out = h;
}
