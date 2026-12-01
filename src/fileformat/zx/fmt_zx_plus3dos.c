/*
 * fileformat/zx/fmt_zx_plus3dos.c - A +3DOS disk with files (see
 * fmt_zx_plus3dos.h).
 */
#include "fileformat/zx/fmt_zx_plus3dos.h"

#include "core/alloc.h"
#include "core/bytes.h"
#include "fileformat/fmt_cpm.h"

#include <string.h>

/* +3DOS's format: track 0 reserved, sectors 1-9. */
static const FmtCpmFormat PLUS3DOS = { "+3DOS", 1u, 1u };

/* File f's 128-byte +3DOS header, its file `bytes` long with it. */
static void put_header(const FmtZxPlus3File *f, uint8_t *out, size_t bytes)
{
    unsigned i, sum = 0;
    memset(out, 0, FMT_CPM_HEADER);
    memcpy(out, "PLUS3DOS", 8);
    out[8] = 0x1A;
    out[9] = 1;                                                    /* issue */
    out[10] = 0;                                                   /* version */
    core_put_le32(out + 11, (uint32_t)bytes);
    out[15] = f->type;
    core_put_le16(out + 16, (uint16_t)f->length);
    core_put_le16(out + 18, f->param1);
    core_put_le16(out + 20, f->param2);
    for (i = 0; i < FMT_CPM_HEADER - 1u; i++) {
        sum += out[i];
    }
    out[FMT_CPM_HEADER - 1u] = (uint8_t)sum;
}

CoreStatus fmt_zx_plus3dos_dsk(const FmtZxPlus3File *files, unsigned count, uint8_t **dsk,
                               size_t *size, CoreError *error)
{
    FmtCpmFile *cpm = (FmtCpmFile *)core_alloc_zero((count ? count : 1u) *
                                                    sizeof *cpm);
    CoreStatus status;
    unsigned i;
    for (i = 0; i < count; i++) {
        memcpy(cpm[i].name, files[i].name, sizeof cpm[i].name);
        put_header(&files[i], cpm[i].header, FMT_CPM_HEADER + files[i].length);
        cpm[i].data = files[i].data;
        cpm[i].length = files[i].length;
    }
    status = fmt_cpm_dsk(&PLUS3DOS, cpm, count, dsk, size, error);
    core_free(cpm);
    return status;
}
