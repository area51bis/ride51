/*
 * emu/pc/pc_video.c - The machine's adapter: the CGA, the MDA or Hercules
 * card, or the VGA's core (EGA, VGA, SVGA).
 */
#include "emu/pc/pc_machine.h"

#include <string.h>

static const char *const NAMES[PC_VIDEO_ADAPTER_COUNT] = {
    "vga", "ega", "cga", "svga", "mda", "hercules",
};

static const char *const MONITORS[PC_VIDEO_MONITOR_COUNT] = {
    "rgb", "composite", "composite-new",
};

/* Names to values, for the tables above. */
static bool parse(const char *const *names, unsigned count, const char *name, unsigned *value)
{
    unsigned i;
    for (i = 0; i < count; i++) {
        if (strcmp(name, names[i]) == 0) {
            *value = i;
            return true;
        }
    }
    return false;
}

const char *pc_video_adapter_name(PcVideoAdapter adapter)
{
    return adapter < PC_VIDEO_ADAPTER_COUNT ? NAMES[adapter] : "";
}

bool pc_video_adapter_parse(const char *name, PcVideoAdapter *adapter)
{
    unsigned value;
    if (!parse(NAMES, PC_VIDEO_ADAPTER_COUNT, name, &value)) {
        return false;
    }
    *adapter = (PcVideoAdapter)value;
    return true;
}

const char *pc_video_monitor_name(PcVideoMonitor monitor)
{
    return monitor < PC_VIDEO_MONITOR_COUNT ? MONITORS[monitor] : "";
}

bool pc_video_monitor_parse(const char *name, PcVideoMonitor *monitor)
{
    unsigned value;
    if (!parse(MONITORS, PC_VIDEO_MONITOR_COUNT, name, &value)) {
        return false;
    }
    *monitor = (PcVideoMonitor)value;
    return true;
}

static PcVideoCard card(const PcMachine *m)
{
    return pc_video_card(m->video);
}

bool pc_video_text(const PcMachine *m, PcVideoText *out)
{
    switch (card(m)) {
    case PC_VIDEO_CARD_CGA: return pc_cga_text(&m->cga, out);
    case PC_VIDEO_CARD_MDA: return pc_mda_text(&m->mda, out);
    default:       return pc_vga_text(&m->vga, out);
    }
}

void pc_video_text_cell(const PcMachine *m, const PcVideoText *text, unsigned index,
                        uint8_t *ch, uint8_t *attr)
{
    switch (card(m)) {
    case PC_VIDEO_CARD_CGA: pc_cga_text_cell(&m->cga, text, index, ch, attr); break;
    case PC_VIDEO_CARD_MDA: pc_mda_text_cell(&m->mda, text, index, ch, attr); break;
    default:       pc_vga_text_cell(&m->vga, text, index, ch, attr); break;
    }
}

void pc_video_picture_size(const PcMachine *m, int *width, int *height)
{
    switch (card(m)) {
    case PC_VIDEO_CARD_CGA: pc_cga_picture_size(&m->cga, width, height); break;
    case PC_VIDEO_CARD_MDA: pc_mda_picture_size(&m->mda, width, height); break;
    default:       pc_vga_picture_size(&m->vga, width, height); break;
    }
}

uint64_t pc_video_picture_key(const PcMachine *m)
{
    switch (card(m)) {
    case PC_VIDEO_CARD_CGA: return pc_cga_picture_key(&m->cga);
    case PC_VIDEO_CARD_MDA: return pc_mda_picture_key(&m->mda);
    default:       return pc_vga_picture_key(&m->vga);
    }
}

void pc_video_redraw(PcMachine *m)
{
    switch (card(m)) {
    case PC_VIDEO_CARD_CGA: pc_cga_redraw(&m->cga); break;
    case PC_VIDEO_CARD_MDA: pc_mda_redraw(&m->mda); break;
    default:       pc_vga_redraw(&m->vga); break;
    }
}

bool pc_video_render(PcMachine *m, uint32_t *pixels, int stride, int width, int height)
{
    switch (card(m)) {
    case PC_VIDEO_CARD_CGA: return pc_cga_render(&m->cga, pixels, stride, width, height);
    case PC_VIDEO_CARD_MDA: return pc_mda_render(&m->mda, pixels, stride, width, height);
    default:       return pc_vga_render(&m->vga, pixels, stride, width, height);
    }
}

uint8_t pc_video_peek(const PcMachine *m, uint32_t address)
{
    switch (card(m)) {
    case PC_VIDEO_CARD_CGA:
        return address >= PC_CGA_FIRST && address <= PC_CGA_LAST
                   ? pc_cga_mem_peek(&m->cga, address) : 0xFF;
    case PC_VIDEO_CARD_MDA:
        return address >= PC_MDA_FIRST && address <= PC_MDA_LAST
                   ? pc_mda_mem_read(&m->mda, address) : 0xFF;
    default:
        return pc_vga_mem_peek_raw(&m->vga, address);
    }
}

void pc_video_poke(PcMachine *m, uint32_t address, uint8_t value)
{
    switch (card(m)) {
    case PC_VIDEO_CARD_CGA:
        if (address >= PC_CGA_FIRST && address <= PC_CGA_LAST) {
            pc_cga_mem_poke(&m->cga, address, value);
        }
        break;
    case PC_VIDEO_CARD_MDA:
        if (address >= PC_MDA_FIRST && address <= PC_MDA_LAST) {
            pc_mda_mem_write(&m->mda, address, value);
        }
        break;
    default:
        pc_vga_mem_poke_raw(&m->vga, address, value);
        break;
    }
}
