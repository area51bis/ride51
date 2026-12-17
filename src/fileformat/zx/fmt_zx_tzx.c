/*
 * fileformat/zx/fmt_zx_tzx.c - A tape as a TZX file (see fmt_zx_tzx.h).
 */
#include "fileformat/zx/fmt_zx_tzx.h"

#include "core/alloc.h"
#include "core/bytes.h"

#include <string.h>

static const uint8_t SIGNATURE[FMT_ZX_TZX_HEADER_SIZE] = {
    'Z', 'X', 'T', 'a', 'p', 'e', '!', 0x1Au, 1u, 20u,
};

#define STANDARD_BLOCK 0x10u   /* ID 10h: the ROM's speed */

CoreStatus fmt_zx_tap_to_tzx(const uint8_t *tap, size_t size, uint8_t **tzx, size_t *tzx_size,
                             CoreError *error)
{
    size_t at = 0, blocks = 0, w;
    uint8_t *out;

    while (at < size) {   /* checked first: each block whole */
        size_t length;
        if (size - at < 2u || (length = core_get_le16(tap + at)) == 0u ||
            size - at - 2u < length) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "TAP: a block cut at byte %zu", at);
        }
        at += 2u + length;
        blocks++;
    }
    if (blocks == 0) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "TAP: an empty tape");
    }
    /* each block: its ID and pause (3 bytes) before the TAP's length and bytes */
    out = (uint8_t *)core_alloc(FMT_ZX_TZX_HEADER_SIZE + size + blocks * 3u);
    memcpy(out, SIGNATURE, sizeof SIGNATURE);
    w = FMT_ZX_TZX_HEADER_SIZE;
    for (at = 0; at < size;) {
        size_t length = core_get_le16(tap + at);
        bool last = at + 2u + length == size;
        out[w++] = STANDARD_BLOCK;
        core_put_le16(out + w, (uint16_t)(last ? 0u : FMT_ZX_TZX_PAUSE_MS));
        w += 2u;
        memcpy(out + w, tap + at, 2u + length);
        w += 2u + length;
        at += 2u + length;
    }
    *tzx = out;
    *tzx_size = w;
    return CORE_STATUS_OK;
}
