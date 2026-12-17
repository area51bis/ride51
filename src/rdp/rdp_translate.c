/*
 * rdp/rdp_translate.c - A target's TRANSLATE from a table (see rdp_translate.h).
 */
#include "rdp/rdp_translate.h"

#define CPU_SPACE 0u

/* The first window of the CPU's showing offset `offset` of the row's space. */
static bool from_space(const RdpTranslation *row, const void *machine, uint32_t cpu_size,
                       uint32_t offset, uint32_t *out)
{
    uint32_t low = offset & ((1u << row->window_bits) - 1u), a, there;
    for (a = low; a < cpu_size; a += 1u << row->window_bits) {
        if (row->to_space(machine, row->space, a, &there) && there == offset) {
            *out = a;
            return true;
        }
    }
    return false;
}

bool rdp_translate_in(const RdpTranslation *rows, unsigned count, const void *machine,
                      uint32_t cpu_size, const RdpAddress *from, unsigned space,
                      RdpAddress *out)
{
    unsigned i;
    *out = *from;
    if (space == from->space) {
        return true;
    }
    if (from->segment != 0 || from->offset > UINT32_MAX) {
        return false;
    }
    for (i = 0; i < count; i++) {
        uint32_t a = (uint32_t)from->offset, there;
        bool     found = false;
        if (from->space == CPU_SPACE && rows[i].space == space) {
            found = a < cpu_size && rows[i].to_space(machine, rows[i].space, a, &there);
        } else if (space == CPU_SPACE && rows[i].space == from->space) {
            found = from_space(&rows[i], machine, cpu_size, a, &there);
        }
        if (found) {
            out->space = (uint8_t)space;
            out->offset = there;
            return true;
        }
    }
    return false;
}

bool rdp_translate_by(const RdpTranslation *rows, unsigned count, const void *machine,
                      const RdpAddress *from, unsigned space, RdpAddress *out)
{
    return rdp_translate_in(rows, count, machine, 0x10000u, from, space, out);
}
