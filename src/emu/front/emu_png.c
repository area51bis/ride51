/*
 * emu/front/emu_png.c - Pictures as PNG files (see emu_front.h).
 */
#include "emu/front/emu_front.h"

#include "core/png.h"
#include "plat/fs.h"

bool emu_write_png(const char *path, const uint32_t *pixels, int stride, int width, int height)
{
    CoreStrBuf png;
    bool ok;
    core_strbuf_init(&png);
    core_png_encode(pixels, stride, width, height, &png);
    ok = plat_file_write_atomic(path, png.data, png.len, NULL) == CORE_STATUS_OK;
    core_strbuf_fini(&png);
    return ok;
}
