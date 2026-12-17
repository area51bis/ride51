/*
 * emu/eeprom24/eeprom24.c - Serial EEPROMs on a two-wire bus (see eeprom24.h).
 */
#include "emu/eeprom24/eeprom24.h"

/* What the chip takes or sends. */
enum {
    EE24_IDLE,      /* till a start (and after a byte not for it) */
    EE24_DEVICE,    /* the first byte */
    EE24_HIGH,      /* the address's high byte */
    EE24_LOW,       /* its low byte */
    EE24_WRITE,     /* data stored */
    EE24_READ       /* data sent */
};

#define DEVICE_CODE 0xA0u   /* 1010 in the first byte's top bits */

static const struct {
    uint32_t size;
    uint16_t page;
    uint8_t  address_bytes;
} TYPES[EE24_TYPE_COUNT] = {
    { 128u,    4u,   0 },   /* X24C01 */
    { 256u,    4u,   1 },   /* X24C02 */
    { 128u,    8u,   1 },   /* 24C01 */
    { 256u,    8u,   1 },   /* 24C02 */
    { 512u,    16u,  1 },   /* 24C04 */
    { 1024u,   16u,  1 },   /* 24C08 */
    { 2048u,   16u,  1 },   /* 24C16 */
    { 4096u,   32u,  2 },   /* 24C32 */
    { 8192u,   32u,  2 },   /* 24C64 */
    { 8192u,   64u,  2 },   /* 24C65 */
    { 16384u,  64u,  2 },   /* 24C128 */
    { 32768u,  64u,  2 },   /* 24C256 */
    { 65536u,  128u, 2 },   /* 24C512 */
};

uint32_t ee24_size(Ee24Type type)
{
    return TYPES[type].size;
}

void ee24_init(Ee24 *chip, Ee24Type type, uint8_t *bytes)
{
    chip->bytes = bytes;
    chip->size_mask = TYPES[type].size - 1u;
    chip->page_mask = (uint16_t)(TYPES[type].page - 1u);
    chip->address_bytes = TYPES[type].address_bytes;
    chip->state = EE24_IDLE;
    chip->bit = 0;
    chip->shift = 0;
    chip->scl = true;
    chip->sda = true;
    chip->rose = false;
    chip->acking = false;
    chip->read_ack = false;
    chip->address = 0;
    chip->dirty = false;
}

/* The first byte: X24C01's address and R/W; the others' device code, top bits and R/W. */
static uint8_t device_byte(Ee24 *chip, uint8_t byte)
{
    bool read = (byte & 1u) != 0;
    if (chip->address_bytes == 0) {
        chip->address = byte >> 1;
        return read ? EE24_READ : EE24_WRITE;
    }
    if ((byte & 0xF0u) != DEVICE_CODE) {
        return EE24_IDLE;
    }
    if (chip->address_bytes == 1) {   /* up to 24C16: the block's bits */
        chip->address = ((uint32_t)(byte & 0x0Eu) << 7 | (chip->address & 0xFFu))
                      & chip->size_mask;
    }
    if (read) {
        return EE24_READ;
    }
    return chip->address_bytes == 2 ? EE24_HIGH : EE24_LOW;
}

/* A byte taken (the machine's): what follows it. */
static uint8_t take(Ee24 *chip, uint8_t byte)
{
    switch (chip->state) {
    case EE24_DEVICE:
        return device_byte(chip, byte);
    case EE24_HIGH:
        chip->address = ((uint32_t)byte << 8) & chip->size_mask;
        return EE24_LOW;
    case EE24_LOW:
        chip->address = ((chip->address & ~0xFFu) | byte) & chip->size_mask;
        return EE24_WRITE;
    default:   /* EE24_WRITE */
        chip->bytes[chip->address] = byte;
        chip->dirty = true;
        chip->address = (chip->address & ~(uint32_t)chip->page_mask)
                      | ((chip->address + 1u) & chip->page_mask);
        return EE24_WRITE;
    }
}

/* SCL rose: a bit sampled, or the acknowledge's clock. */
static void rise(Ee24 *chip)
{
    chip->rose = true;
    if (chip->bit < 8u) {
        chip->shift = (uint8_t)(chip->shift << 1 | (chip->sda ? 1u : 0u));
    } else if (chip->state == EE24_READ && !chip->acking) {
        chip->read_ack = !chip->sda;
    }
}

/* SCL fell: the next bit; after the eighth, the byte taken (or sent); after the
 * acknowledge, the next byte. */
static void fall(Ee24 *chip)
{
    if (!chip->rose) {   /* the fall after a start */
        return;
    }
    chip->rose = false;
    if (chip->bit < 8u) {
        chip->bit++;
        if (chip->bit == 8u && chip->state != EE24_READ) {
            chip->state = take(chip, chip->shift);
            chip->acking = chip->state != EE24_IDLE;
        }
        return;
    }
    chip->bit = 0;
    if (chip->acking) {
        chip->acking = false;
    } else if (chip->state == EE24_READ) {
        chip->address = (chip->address + 1u) & chip->size_mask;
        if (!chip->read_ack) {
            chip->state = EE24_IDLE;
        }
    }
}

void ee24_lines(Ee24 *chip, bool scl, bool sda)
{
    bool was_scl = chip->scl, was_sda = chip->sda;
    chip->scl = scl;
    chip->sda = sda;
    if (was_scl && scl && was_sda != sda) {   /* a start or a stop */
        chip->state = sda ? EE24_IDLE : EE24_DEVICE;
        chip->bit = 0;
        chip->rose = false;
        chip->acking = false;
        chip->shift = 0;
    } else if (chip->state == EE24_IDLE) {
        return;
    } else if (!was_scl && scl) {
        rise(chip);
    } else if (was_scl && !scl) {
        fall(chip);
    }
}

bool ee24_sda(const Ee24 *chip)
{
    bool out = true;
    if (chip->acking) {
        out = false;
    } else if (chip->state == EE24_READ && chip->bit < 8u) {
        out = (chip->bytes[chip->address] >> (7u - chip->bit)) & 1u;
    }
    return chip->sda && out;
}
