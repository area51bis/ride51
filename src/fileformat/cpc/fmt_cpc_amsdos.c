/*
 * fileformat/cpc/fmt_cpc_amsdos.c - An AMSDOS disk with a program (see
 * fmt_cpc_amsdos.h).
 */
#include "fileformat/cpc/fmt_cpc_amsdos.h"

#include "core/bytes.h"
#include "fileformat/fmt_cpm.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* AMSDOS's data format: no reserved track, sectors C1h-C9h. */
static const FmtCpmFormat DATA_FORMAT = { "AMSDOS", 0u, 0xC1u };

#define CHECKSUMMED 67u   /* the header's bytes its checksum adds */

/* The header's fields. */
#define H_TYPE   0x12u
#define H_LOAD   0x15u
#define H_LOGICAL 0x18u
#define H_ENTRY  0x1Au
#define H_LENGTH 0x40u    /* 24 bits */

static unsigned header_sum(const uint8_t *h)
{
    unsigned i, sum = 0;
    for (i = 0; i < CHECKSUMMED; i++) {
        sum += h[i];
    }
    return sum & 0xFFFFu;
}

void fmt_cpc_amsdos_name(const char *name, char out[FMT_CPC_AMSDOS_NAME + 1])
{
    size_t n = 0;
    for (; *name && n < FMT_CPM_NAME; name++) {
        if (isalnum((unsigned char)*name)) {
            out[n++] = (char)toupper((unsigned char)*name);
        }
    }
    out[n] = '\0';
    if (n == 0) {
        strcpy(out, "PROGRAM");
    }
}

static void put_header(const FmtCpmFile *f, uint16_t load, uint16_t entry,
                       uint8_t *out)
{
    memset(out, 0, FMT_CPM_HEADER);
    memset(out + 1, ' ', FMT_CPM_NAME + FMT_CPM_EXT);
    memcpy(out + 1, f->name, strlen(f->name));
    memcpy(out + 1 + FMT_CPM_NAME, f->ext, strlen(f->ext));
    out[H_TYPE] = FMT_CPC_AMSDOS_BINARY;
    core_put_le16(out + H_LOAD, load);
    core_put_le16(out + H_LOGICAL, (uint16_t)f->length);
    core_put_le16(out + H_ENTRY, entry);
    out[H_LENGTH] = (uint8_t)f->length;
    out[H_LENGTH + 1u] = (uint8_t)(f->length >> 8);
    out[H_LENGTH + 2u] = (uint8_t)(f->length >> 16);
    core_put_le16(out + CHECKSUMMED, (uint16_t)header_sum(out));
}

bool fmt_cpc_amsdos_header_read(const uint8_t header[128], FmtCpcAmsdosHeader *out)
{
    if (header_sum(header) != core_get_le16(header + CHECKSUMMED)) {
        return false;
    }
    out->type = header[H_TYPE];
    out->load = core_get_le16(header + H_LOAD);
    out->entry = core_get_le16(header + H_ENTRY);
    out->length = (uint32_t)header[H_LENGTH] | (uint32_t)header[H_LENGTH + 1u] << 8 |
                  (uint32_t)header[H_LENGTH + 2u] << 16;
    return true;
}

CoreStatus fmt_cpc_amsdos_dsk_files(const char *name, const FmtCpcAmsdosFile *files,
                                    unsigned count, uint8_t **dsk, size_t *size,
                                    CoreError *error)
{
    FmtCpmFile list[FMT_CPM_ENTRIES];
    unsigned i;
    CoreStatus status;
    if (count > FMT_CPM_ENTRIES) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED, "AMSDOS: %u files on a disk",
                              count);
    }
    for (i = 0; i < count; i++) {
        const FmtCpcAmsdosFile *f = &files[i];
        if (f->length > 0x10000u - f->load) {
            return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                  "AMSDOS: %u bytes from %04Xh go past the memory's end",
                                  (unsigned)f->length, (unsigned)f->load);
        }
        memset(&list[i], 0, sizeof list[i]);
        fmt_cpc_amsdos_name(name, list[i].name);
        snprintf(list[i].ext, sizeof list[i].ext, "%s", f->ext);
        list[i].data = f->data;
        list[i].length = f->length;
        put_header(&list[i], f->load, f->entry, list[i].header);
    }
    status = fmt_cpm_dsk(&DATA_FORMAT, list, count, dsk, size, error);
    return status;
}

CoreStatus fmt_cpc_amsdos_dsk(const char *name, const uint8_t *data, size_t length,
                              uint16_t load, uint16_t entry, uint8_t **dsk, size_t *size,
                              CoreError *error)
{
    FmtCpcAmsdosFile file = { "BIN", data, length, load, entry };
    return fmt_cpc_amsdos_dsk_files(name, &file, 1, dsk, size, error);
}
