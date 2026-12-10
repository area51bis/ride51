/*
 * emu/ppi/ppi8255.c - The 8255 PPI (see ppi8255.h).
 */
#include "emu/ppi/ppi8255.h"

#include <string.h>

void ppi_reset(Ppi8255 *p, bool asic)
{
    memset(p, 0, sizeof *p);
    p->asic = asic;
    /* after a reset every port is an input */
    p->control = 0x80u | PPI_A_INPUT | PPI_B_INPUT | PPI_C_UPPER_INPUT |
                 PPI_C_LOWER_INPUT;
}

void ppi_write(Ppi8255 *p, unsigned port, uint8_t value)
{
    if (port < 3) {
        p->out[port] = value;
    } else if (value & 0x80u) {
        p->control = value;
        memset(p->out, 0, p->asic ? 2u : sizeof p->out);
    } else {
        uint8_t bit = (uint8_t)(1u << ((value >> 1) & 7u));
        p->out[2] = (value & 1u) ? (uint8_t)(p->out[2] | bit) : (uint8_t)(p->out[2] & ~bit);
    }
}

/* The bits of `port` that are inputs. */
static uint8_t input_bits(const Ppi8255 *p, unsigned port)
{
    switch (port) {
    case 0:
        return (p->control & PPI_A_INPUT) ? 0xFFu : 0x00u;
    case 1:
        return (p->control & PPI_B_INPUT) ? 0xFFu : 0x00u;
    default:
        return (uint8_t)(((p->control & PPI_C_UPPER_INPUT) ? 0xF0u : 0x00u) |
                         ((p->control & PPI_C_LOWER_INPUT) ? 0x0Fu : 0x00u));
    }
}

uint8_t ppi_read(const Ppi8255 *p, unsigned port, uint8_t input)
{
    uint8_t in = input_bits(p, port);
    return (uint8_t)((input & in) | (p->out[port] & (uint8_t)~in));
}

uint8_t ppi_output(const Ppi8255 *p, unsigned port)
{
    return (uint8_t)(p->out[port] | input_bits(p, port));
}
