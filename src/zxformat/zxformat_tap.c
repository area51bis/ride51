/*
 * zxformat/zxformat_tap.c - Writing TAP files (see zxformat_tap.h).
 */
#include "zxformat/zxformat_tap.h"

#include <string.h>

size_t zxformat_tap_block(uint8_t *out, size_t capacity, uint8_t flag, const uint8_t *bytes,
                          size_t size)
{
    size_t i;
    uint8_t sum = flag;
    if (size + 4 > capacity || size + 2 > 0xFFFFu) {
        return 0;
    }
    out[0] = (uint8_t)(size + 2);
    out[1] = (uint8_t)((size + 2) >> 8);
    out[2] = flag;
    for (i = 0; i < size; i++) {
        out[3 + i] = bytes[i];
        sum ^= bytes[i];
    }
    out[3 + size] = sum;
    return size + 4;
}

size_t zxformat_tap_header(uint8_t *out, size_t capacity, uint8_t type, const char *name,
                           uint16_t length, uint16_t param1, uint16_t param2)
{
    uint8_t header[17];
    size_t n = strlen(name);
    header[0] = type;
    memset(header + 1, ' ', 10);
    memcpy(header + 1, name, n < 10 ? n : 10);
    header[11] = (uint8_t)length;
    header[12] = (uint8_t)(length >> 8);
    header[13] = (uint8_t)param1;
    header[14] = (uint8_t)(param1 >> 8);
    header[15] = (uint8_t)param2;
    header[16] = (uint8_t)(param2 >> 8);
    return zxformat_tap_block(out, capacity, ZXFORMAT_TAP_FLAG_HEADER, header, sizeof header);
}
