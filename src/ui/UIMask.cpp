#include "ui/UIMask.h"

#include "app/dirs.h"
#include "core/alloc.h"

#include <ctype.h>
#include <stdio.h>

/* The number at *p (after blanks and comments), or -1. */
static int pbmNumber(const char **p, const char *end)
{
    int n = -1;
    for (;;) {
        while (*p < end && isspace((unsigned char)**p)) {
            (*p)++;
        }
        if (*p < end && **p == '#') {
            while (*p < end && **p != '\n') {
                (*p)++;
            }
            continue;
        }
        break;
    }
    while (*p < end && **p >= '0' && **p <= '9' && n < 1000) {
        n = (n < 0 ? 0 : n * 10) + (**p - '0');
        (*p)++;
    }
    return n;
}

bool UIMaskFile::parsePbm(const char *data, size_t size, int maxW, int maxH, UIMask *out,
                          uint16_t *rows)
{
    const char *p = data, *end = data + size;
    int         w, h, y, bytes;
    if (size < 2 || p[0] != 'P' || p[1] != '4') {
        return false;
    }
    p += 2;
    w = pbmNumber(&p, end);
    h = pbmNumber(&p, end);
    if (w <= 0 || h <= 0 || w > maxW || h > maxH || w > MAX_SIZE || p == end ||
        !isspace((unsigned char)*p)) {
        return false;
    }
    p++;   /* one blank before the bits */
    bytes = (w + 7) / 8;
    if ((size_t)(end - p) < (size_t)(bytes * h)) {
        return false;
    }
    for (y = 0; y < h; y++, p += bytes) {
        uint16_t row = (uint16_t)((unsigned char)p[0] << 8);
        if (bytes > 1) {
            row = (uint16_t)(row | (unsigned char)p[1]);
        }
        rows[y] = (uint16_t)(row & (0xFFFFu << (16 - w)));   /* the padding is not ink */
    }
    out->width = (uint8_t)w;
    out->height = (uint8_t)h;
    out->rows = rows;
    return true;
}

bool UIMaskFile::load(const char *dir, const char *name, int maxW, int maxH, UIMask *out,
                      uint16_t *rows, CoreError *err)
{
    char   file[80];
    char  *data = NULL;
    size_t size = 0;
    int    n = snprintf(file, sizeof file, "%s/", dir);
    bool   ok;
    for (size_t i = 0; name[i] && n < (int)sizeof file - 5; i++) {
        file[n++] = name[i] == '_' ? '-' : (char)tolower((unsigned char)name[i]);
    }
    snprintf(file + n, sizeof file - (size_t)n, ".pbm");
    if (app_dir_read(APP_DIR_ICONS, file, &data, &size, err) != CORE_STATUS_OK) {
        return false;
    }
    ok = parsePbm(data, size, maxW, maxH, out, rows);
    core_free(data);
    if (!ok) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR,
                       "data/icons/%s: not a binary PBM of at most %dx%d pixels", file, maxW,
                       maxH);
    }
    return ok;
}
