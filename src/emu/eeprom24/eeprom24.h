/*
 * emu/eeprom24/eeprom24.h - serial EEPROMs on a two-wire bus (I2C): Xicor's
 * X24C01 and X24C02 and the 24C01-24C512 family, as cartridges keep their
 * saves in them (the Mega Drive's, 21 §5).
 *
 * The machine drives the clock (SCL) and the data (SDA) and reads the data
 * back; the chip:
 * - a start (SDA falling while SCL is high) begins a command, a stop (SDA
 *   rising while SCL is high) ends it;
 * - each byte is 8 bits, most significant first, sampled as SCL rises; the
 *   receiver pulls SDA low during a ninth clock (the acknowledge);
 * - X24C01 ("mode 1"): the first byte the address's 7 bits and the R/W bit;
 * - the others: the first byte 1010, three bits (the address's top bits up
 *   to 24C16, else the chip's pins, ignored) and R/W; a write then sends
 *   the address (one byte, or two from 24C32) and the data;
 * - a write stores each byte as it comes, the address counting within its
 *   page; a read sends bytes from the address, counting over the whole
 *   array, until the machine leaves out its acknowledge.
 * Sources: Xicor's X24C01 and Microchip's 24C02/24C16/24C65 data sheets;
 * Eke-Eke's notes on the Mega Drive's boards.
 *
 * The bytes are the caller's (kept as a save); a write sets `dirty`.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_EEPROM24_EEPROM24_H
#define EMU_EEPROM24_EEPROM24_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef enum Ee24Type {
    EE24_X24C01,
    EE24_X24C02,
    EE24_24C01,
    EE24_24C02,
    EE24_24C04,
    EE24_24C08,
    EE24_24C16,
    EE24_24C32,
    EE24_24C64,
    EE24_24C65,
    EE24_24C128,
    EE24_24C256,
    EE24_24C512,
    EE24_TYPE_COUNT
} Ee24Type;

typedef struct Ee24 {
    uint8_t *bytes;        /* ee24_size(type) of them, the caller's */
    uint32_t size_mask;
    uint16_t page_mask;
    uint8_t  address_bytes;   /* after the first byte: 0 (X24C01), 1 or 2 */
    uint8_t  state;
    uint8_t  bit;          /* of the byte: 0-7 its bits, 8 the acknowledge */
    uint8_t  shift;
    bool     scl, sda;     /* the lines as the machine drives them */
    bool     rose;         /* SCL rose since the start or the last fall: a bit clocked */
    bool     acking;       /* the ninth clock the chip's acknowledge of a byte taken */
    bool     read_ack;     /* a read's byte acknowledged by the machine */
    uint32_t address;
    bool     dirty;
} Ee24;

/* The array's size in bytes. */
uint32_t ee24_size(Ee24Type type);

/* Idle, both lines high, over `bytes` (ee24_size(type)). */
void ee24_init(Ee24 *chip, Ee24Type type, uint8_t *bytes);

/* The machine's lines changed (or not). */
void ee24_lines(Ee24 *chip, bool scl, bool sda);

/* SDA as read: the machine's and the chip's, wired-and. */
bool ee24_sda(const Ee24 *chip);

CORE_EXTERN_C_END

#endif /* EMU_EEPROM24_EEPROM24_H */
