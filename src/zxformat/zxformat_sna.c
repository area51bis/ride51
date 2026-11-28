/*
 * zxformat/zxformat_sna.c - The SNA format (see zxformat_sna.h).
 */
#include "zxformat/zxformat_sna.h"

#include "core/bytes.h"

#include <string.h>

void zxformat_sna_write_header(const ZxFormatSnaRegs *regs, uint8_t out[ZXFORMAT_SNA_HEADER])
{
    out[0] = regs->i;
    core_put_le16(out + 1, regs->hl2);
    core_put_le16(out + 3, regs->de2);
    core_put_le16(out + 5, regs->bc2);
    core_put_le16(out + 7, regs->af2);
    core_put_le16(out + 9, regs->hl);
    core_put_le16(out + 11, regs->de);
    core_put_le16(out + 13, regs->bc);
    core_put_le16(out + 15, regs->iy);
    core_put_le16(out + 17, regs->ix);
    out[19] = (uint8_t)(regs->iff2 ? 0x04 : 0x00);
    out[20] = regs->r;
    core_put_le16(out + 21, regs->af);
    core_put_le16(out + 23, regs->sp);
    out[25] = regs->im;
    out[26] = regs->border;
}

void zxformat_sna_read_header(const uint8_t in[ZXFORMAT_SNA_HEADER], ZxFormatSnaRegs *regs)
{
    regs->i = in[0];
    regs->hl2 = core_get_le16(in + 1);
    regs->de2 = core_get_le16(in + 3);
    regs->bc2 = core_get_le16(in + 5);
    regs->af2 = core_get_le16(in + 7);
    regs->hl = core_get_le16(in + 9);
    regs->de = core_get_le16(in + 11);
    regs->bc = core_get_le16(in + 13);
    regs->iy = core_get_le16(in + 15);
    regs->ix = core_get_le16(in + 17);
    regs->iff2 = ((in[19] >> 2) & 1u) != 0;
    regs->r = in[20];
    regs->af = core_get_le16(in + 21);
    regs->sp = core_get_le16(in + 23);
    regs->im = (uint8_t)(in[25] & 3u);
    regs->border = (uint8_t)(in[26] & 7u);
}

size_t zxformat_sna128_write(const ZxFormatSnaRegs *regs, uint16_t pc, uint8_t port_7ffd,
                             const uint8_t *const banks[8], uint8_t *out)
{
    unsigned page = port_7ffd & 7u, bank;
    size_t at = ZXFORMAT_SNA48_SIZE;
    zxformat_sna_write_header(regs, out);
    memcpy(out + ZXFORMAT_SNA_HEADER, banks[5], ZXFORMAT_BANK_SIZE);
    memcpy(out + ZXFORMAT_SNA_HEADER + ZXFORMAT_BANK_SIZE, banks[2], ZXFORMAT_BANK_SIZE);
    memcpy(out + ZXFORMAT_SNA_HEADER + 2 * ZXFORMAT_BANK_SIZE, banks[page], ZXFORMAT_BANK_SIZE);
    core_put_le16(out + at, pc);
    out[at + 2] = port_7ffd;
    out[at + 3] = 0;                                   /* TR-DOS not paged */
    at += 4;
    for (bank = 0; bank < 8; bank++) {
        if (bank == 5 || bank == 2 || bank == page) {
            continue;
        }
        memcpy(out + at, banks[bank], ZXFORMAT_BANK_SIZE);
        at += ZXFORMAT_BANK_SIZE;
    }
    return at;
}
