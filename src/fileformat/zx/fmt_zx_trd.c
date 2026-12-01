/*
 * fileformat/zx/fmt_zx_trd.c - TR-DOS disk images (see fmt_zx_trd.h).
 */
#include "fileformat/zx/fmt_zx_trd.h"

#include <string.h>

#define INFO_FREE_SECTOR 0xE1u
#define INFO_FREE_TRACK  0xE2u
#define INFO_TYPE        0xE3u
#define INFO_FILES       0xE4u
#define INFO_FREE        0xE5u
#define INFO_ID          0xE7u
#define INFO_PASSWORD    0xEAu   /* 9 bytes, spaces */
#define INFO_DELETED     0xF4u
#define INFO_LABEL       0xF5u   /* 8 bytes */

#define TYPE_FIRST 0x16u
#define TYPE_LAST  0x19u
#define TYPE_ONE_SIDE  0x08u     /* read from the type: one side (18h, 19h) */
#define TYPE_40        0x01u     /* read from the type: 40 tracks (17h, 19h) */

size_t fmt_zx_trd_size(const FmtZxTrdGeometry *g)
{
    return (size_t)g->cylinders * g->sides * FMT_ZX_TRD_TRACK_SIZE;
}

bool fmt_zx_trd_geometry(const uint8_t *d, size_t size, FmtZxTrdGeometry *g)
{
    if (size == 0 || size > FMT_ZX_TRD_MAX_CYLINDERS * 2u * FMT_ZX_TRD_TRACK_SIZE) {
        return false;
    }
    g->sides = 2;
    g->cylinders = 0;
    if (size > FMT_ZX_TRD_INFO + INFO_ID && d[FMT_ZX_TRD_INFO + INFO_ID] == FMT_ZX_TRD_ID &&
        d[FMT_ZX_TRD_INFO + INFO_TYPE] >= TYPE_FIRST &&
        d[FMT_ZX_TRD_INFO + INFO_TYPE] <= TYPE_LAST) {
        uint8_t type = d[FMT_ZX_TRD_INFO + INFO_TYPE];
        g->sides = (type & TYPE_ONE_SIDE) ? 1u : 2u;
        g->cylinders = (type & TYPE_40) ? 40u : 80u;
    }
    while (fmt_zx_trd_size(g) < size) {               /* a longer file: more tracks */
        g->cylinders++;
    }
    if (g->cylinders > FMT_ZX_TRD_MAX_CYLINDERS) {
        return false;
    }
    return true;
}

void fmt_zx_trd_blank(uint8_t *out, const FmtZxTrdGeometry *g, const char *label)
{
    uint8_t *info = out + FMT_ZX_TRD_INFO;
    unsigned free_sectors = (g->cylinders * g->sides - 1u) * FMT_ZX_TRD_SECTORS;
    size_t i, length = label != NULL ? strlen(label) : 0;
    memset(out, 0, fmt_zx_trd_size(g));
    info[INFO_FREE_SECTOR] = 0;
    info[INFO_FREE_TRACK] = 1;
    info[INFO_TYPE] = (uint8_t)(TYPE_FIRST + (g->cylinders == 40 ? 1u : 0u) +
                                (g->sides == 1 ? 2u : 0u));
    info[INFO_FILES] = 0;
    info[INFO_FREE] = (uint8_t)free_sectors;
    info[INFO_FREE + 1] = (uint8_t)(free_sectors >> 8);
    info[INFO_ID] = FMT_ZX_TRD_ID;
    memset(info + INFO_PASSWORD, ' ', 9);
    info[INFO_DELETED] = 0;
    for (i = 0; i < 8; i++) {
        info[INFO_LABEL + i] = (uint8_t)(i < length ? label[i] : ' ');
    }
}
