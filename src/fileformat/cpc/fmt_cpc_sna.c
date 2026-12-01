/*
 * fileformat/cpc/fmt_cpc_sna.c - The CPC's SNA snapshots (see
 * fmt_cpc_sna.h).
 */
#include "fileformat/cpc/fmt_cpc_sna.h"

#include "core/bytes.h"

#include <string.h>

size_t fmt_cpc_sna_write(const FmtCpcSna *s, const uint8_t *ram, size_t ram_size,
                         uint8_t *out)
{
    uint8_t *h = out;
    memset(h, 0, FMT_CPC_SNA_HEADER);
    memcpy(h, FMT_CPC_SNA_MAGIC, 8);
    h[FMT_CPC_SNA_VERSION] = 2;
    core_put_le16(h + FMT_CPC_SNA_SP, s->sp);
    core_put_le16(h + FMT_CPC_SNA_PC, s->pc);
    h[FMT_CPC_SNA_IM] = s->im;
    h[FMT_CPC_SNA_IFF1] = h[FMT_CPC_SNA_IFF2] = s->interrupts ? 1u : 0u;
    memcpy(h + FMT_CPC_SNA_GA_INKS, s->inks, sizeof s->inks);
    h[FMT_CPC_SNA_GA_MODE] = s->mode_register;
    memcpy(h + FMT_CPC_SNA_CRTC_REGS, s->crtc, sizeof s->crtc);
    h[FMT_CPC_SNA_PPI + 3] = s->ppi_control;
    core_put_le16(h + FMT_CPC_SNA_RAM_KB, (uint16_t)(ram_size / 1024u));
    h[FMT_CPC_SNA_MODEL] = s->model;
    memcpy(out + FMT_CPC_SNA_HEADER, ram, ram_size);
    return FMT_CPC_SNA_HEADER + ram_size;
}
