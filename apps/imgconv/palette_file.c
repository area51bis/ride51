/*
 * apps/imgconv/palette_file.c - A palette file's colors (palette_file.h).
 */
#include "palette_file.h"

#include "core/path.h"
#include "core/str.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A line of a text: from *at to its end (its \r too), *at moved past it; false at the end. */
static bool next_line(const char *text, size_t size, size_t *at, CoreStr *line)
{
    size_t end = *at;
    if (*at >= size) {
        return false;
    }
    while (end < size && text[end] != '\n') {
        end++;
    }
    *line = core_str_make(text + *at, end - *at);
    if (line->len && line->ptr[line->len - 1] == '\r') {   /* (Windows' lines) */
        line->len--;
    }
    *line = core_str_trim(*line);
    *at = end + 1;
    return true;
}

/* line's color "R G B[ name]" into *rgb; false when it is not one, or past 255 */
static bool color_of(CoreStr line, uint32_t *rgb)
{
    char buf[64];
    int r, g, b;
    size_t n = line.len < sizeof buf - 1 ? line.len : sizeof buf - 1;
    memcpy(buf, line.ptr, n);
    buf[n] = '\0';
    if (sscanf(buf, "%d %d %d", &r, &g, &b) != 3 || (r | g | b) < 0 || r > 255 || g > 255 ||
        b > 255) {
        return false;
    }
    *rgb = (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
    return true;
}

const char *palette_file_read(const char *text, size_t size, uint32_t *rgb, int most,
                              int *count)
{
    static char why[64];
    size_t at = 0;
    CoreStr line = CORE_STR_LIT("");
    bool gimp, jasc;
    long expected = -1;   /* JASC's count */
    *count = 0;
    next_line(text, size, &at, &line);
    gimp = core_str_eq(line, CORE_STR_LIT("GIMP Palette"));
    jasc = core_str_eq(line, CORE_STR_LIT("JASC-PAL"));
    if (!gimp && !jasc) {
        return "not a GIMP (.gpl) or JASC (.pal) palette";
    }
    if (jasc) {   /* its version, then how many colors */
        char n[16] = "";
        if (!next_line(text, size, &at, &line) || !next_line(text, size, &at, &line) ||
            line.len == 0 || line.len >= sizeof n) {
            return "a JASC palette without its count of colors";
        }
        memcpy(n, line.ptr, line.len);
        expected = strtol(n, NULL, 10);
    }
    while (next_line(text, size, &at, &line)) {
        uint32_t c;
        if (line.len == 0 || line.ptr[0] == '#' ||
            (gimp && memchr(line.ptr, ':', line.len) != NULL && !color_of(line, &c))) {
            continue;   /* blank, a comment, GIMP's "Name:" and "Columns:" */
        }
        if (!color_of(line, &c)) {
            return "a line that is not a color (R G B, each 0-255)";
        }
        if (*count >= most) {
            snprintf(why, sizeof why, "more than the %d colors there are", most);
            return why;
        }
        rgb[(*count)++] = c;
    }
    if (*count == 0) {
        return "no colors";
    }
    if (jasc && expected != *count) {
        return "a JASC palette whose count is not its colors'";
    }
    return NULL;
}

bool palette_file_named(const char *path)
{
    CoreStr name = core_path_filename(core_str_from_cstr(path));
    return core_path_match(CORE_STR_LIT("*.gpl"), name, true) ||
           core_path_match(CORE_STR_LIT("*.pal"), name, true);
}
