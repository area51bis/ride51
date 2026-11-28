/*
 * emu/pc/pc_video.c - The machine's adapter: the CGA or the VGA's core
 * (EGA, VGA).
 */
#include "emu/pc/pc_machine.h"

#include <string.h>

static const char *const NAMES[PC_VIDEO_ADAPTER_COUNT] = { "vga", "ega", "cga", "svga" };

const char *pc_video_adapter_name(PcVideoAdapter adapter)
{
    return adapter < PC_VIDEO_ADAPTER_COUNT ? NAMES[adapter] : "";
}

bool pc_video_adapter_parse(const char *name, PcVideoAdapter *adapter)
{
    unsigned i;
    for (i = 0; i < PC_VIDEO_ADAPTER_COUNT; i++) {
        if (strcmp(name, NAMES[i]) == 0) {
            *adapter = (PcVideoAdapter)i;
            return true;
        }
    }
    return false;
}

static bool cga(const PcMachine *m)
{
    return m->video == PC_VIDEO_CGA;
}

bool pc_video_text(const PcMachine *m, PcVideoText *out)
{
    return cga(m) ? pc_cga_text(&m->cga, out) : pc_vga_text(&m->vga, out);
}

void pc_video_text_cell(const PcMachine *m, const PcVideoText *text, unsigned index,
                        uint8_t *ch, uint8_t *attr)
{
    if (cga(m)) {
        pc_cga_text_cell(&m->cga, text, index, ch, attr);
    } else {
        pc_vga_text_cell(&m->vga, text, index, ch, attr);
    }
}

void pc_video_picture_size(const PcMachine *m, int *width, int *height)
{
    if (cga(m)) {
        pc_cga_picture_size(&m->cga, width, height);
    } else {
        pc_vga_picture_size(&m->vga, width, height);
    }
}

uint64_t pc_video_picture_key(const PcMachine *m)
{
    return cga(m) ? pc_cga_picture_key(&m->cga) : pc_vga_picture_key(&m->vga);
}

void pc_video_redraw(PcMachine *m)
{
    if (cga(m)) {
        pc_cga_redraw(&m->cga);
    } else {
        pc_vga_redraw(&m->vga);
    }
}

bool pc_video_render(PcMachine *m, uint32_t *pixels, int stride, int width, int height)
{
    return cga(m) ? pc_cga_render(&m->cga, pixels, stride, width, height)
                  : pc_vga_render(&m->vga, pixels, stride, width, height);
}

uint8_t pc_video_peek(const PcMachine *m, uint32_t address)
{
    if (cga(m)) {
        return address >= PC_CGA_FIRST && address <= PC_CGA_LAST
                   ? pc_cga_mem_read(&m->cga, address) : 0xFF;
    }
    return pc_vga_mem_peek_raw(&m->vga, address);
}

void pc_video_poke(PcMachine *m, uint32_t address, uint8_t value)
{
    if (cga(m)) {
        if (address >= PC_CGA_FIRST && address <= PC_CGA_LAST) {
            pc_cga_mem_write(&m->cga, address, value);
        }
        return;
    }
    pc_vga_mem_poke_raw(&m->vga, address, value);
}
