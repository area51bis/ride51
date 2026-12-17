/*
 * emu/atari/atari_cart.h - Cartridges: CAR files and raw ROMs, their banks (22 §9).
 *
 * A cartridge drives 8000h-9FFFh (RD4) and A000h-BFFFh (RD5) with banks of its ROM, which
 * its control area (D500h-D5FFh, CCTL) switches: by the address accessed (reads too, for
 * most), or by the byte written. The kinds are a table (ATARI_CART_TYPES): their sizes,
 * which accesses switch, how (a select function) and what each window then shows (a
 * layout function), with CAR's type numbers (Altirra's and atari800's). The 800's right slot
 * kinds show only there (8000h-9FFFh). Bounty Bob's switches by accesses of its own windows
 * instead (8FF6h-8FF9h, 9FF6h-9FF9h): the machine gives a kind's hot pages' accesses to
 * atari_cart_touch. Atrax's scrambled kinds have their EPROM's address and data lines crossed
 * (a wiring): their ROM is kept as the computer reads it, crossed back for a CAR file.
 *
 * A CAR file: "CART", its type (32 bits, big-endian), the sum of its ROM's bytes (32 bits,
 * big-endian), 4 bytes unused, the ROM. A raw ROM of 2, 4, 8 or 16 KB is taken for the
 * standard kind of its size; another size needs a CAR file.
 *
 * Its windows, as 2 KB pages (8000h-BFFFh): an offset in its ROM, ATARI_CART_OFF (not
 * driven: what the computer has there shows) or ATARI_CART_FILL (FFh).
 *
 * Ownership: the cartridge owns its ROM (atari_cart_close). Thread-safety: none.
 */
#ifndef EMU_ATARI_ATARI_CART_H
#define EMU_ATARI_ATARI_CART_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define ATARI_CART_PAGES 8          /* 8000h-BFFFh in 2 KB pages */
#define ATARI_CART_OFF   (-1)
#define ATARI_CART_FILL  (-2)

typedef struct AtariCart AtariCart;
typedef void (*AtariCartSelect)(AtariCart *cart, uint8_t address, uint8_t value);
typedef void (*AtariCartLayout)(const AtariCart *cart, int32_t pages[ATARI_CART_PAGES]);
typedef void (*AtariCartTouch)(AtariCart *cart, uint16_t address);

/* How a cartridge's EPROM is wired to the port: the EPROM's address line for each of the
 * port's (A0-A15, then the bank's A16), the port's data line for each of the EPROM's Q0-Q7. */
typedef struct AtariCartWiring {
    uint8_t address[17];
    uint8_t data[8];
} AtariCartWiring;

typedef struct AtariCartType {
    uint8_t          id;          /* CAR's type number */
    const char      *name;
    uint16_t         kb;
    bool             right;       /* the 800's right slot (8000h-9FFFh) */
    bool             on_read;     /* reads of its control area switch too */
    bool             readable;    /* reads of its control area's first 32 bytes give its bank */
    uint8_t          low, high;   /* the control area's addresses that switch (D5xxh) */
    AtariCartSelect  select;      /* NULL: none */
    AtariCartLayout  layout;
    uint8_t          mask;        /* the bank's bits */
    uint8_t          off_bit;     /* the bit that switches the cartridge off (0: none) */
    const int32_t   *fixed;       /* the pages of a kind that does not bank */
    const uint8_t   *map;         /* an OSS's: the control area's low 4 bits to the bank */
    uint32_t         base;        /* an OSS's B000h-BFFFh: its offset in the ROM */
    uint32_t         reset;       /* its bank as the machine starts */
    uint8_t          hot;         /* its pages (a bit each) whose accesses go to touch */
    AtariCartTouch   touch;
    const AtariCartWiring *wiring; /* NULL: straight */
} AtariCartType;

struct AtariCart {
    const AtariCartType *type;    /* NULL: none */
    uint8_t             *rom;
    size_t               size;
    uint32_t             bank;
    bool                 off;
};

extern const AtariCartType ATARI_CART_TYPES[];
extern const size_t ATARI_CART_TYPE_COUNT;

/* A CAR file or a raw ROM into `cart`, at its start. False with why in `error` (`cart`
 * untouched). */
bool atari_cart_open(AtariCart *cart, const uint8_t *data, size_t size, CoreError *error);
void atari_cart_close(AtariCart *cart);
/* Its banks as the machine starts. */
void atari_cart_reset(AtariCart *cart);

/* An access of the control area (D500h + `address`; `write`: `value` written): whether its
 * windows changed. A read's value: the cartridge's, or `bus` where it drives nothing. */
bool    atari_cart_access(AtariCart *cart, uint8_t address, uint8_t value, bool write);
uint8_t atari_cart_read(const AtariCart *cart, uint8_t address, uint8_t bus);

/* The pages of 8000h-BFFFh (a bit each) whose accesses switch its banks (none: 0), and an
 * access of one of them (`address` 8000h-BFFFh): whether its windows changed. */
uint8_t atari_cart_hot(const AtariCart *cart);
bool    atari_cart_touch(AtariCart *cart, uint16_t address);

/* What 8000h-BFFFh show now (ATARI_CART_OFF everywhere without a cartridge). */
void atari_cart_pages(const AtariCart *cart, int32_t pages[ATARI_CART_PAGES]);

/* The cartridge as a CAR file (core_free it). */
void atari_cart_image(const AtariCart *cart, uint8_t **out, size_t *size);

CORE_EXTERN_C_END

#endif /* EMU_ATARI_ATARI_CART_H */
