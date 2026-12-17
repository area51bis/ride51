/*
 * emu/atari/atari_model.h - The Atari 8-bit computers' models as data (22 §3, D-148).
 *
 * A model is its family (the XL/XE's PORTB-controlled memory or the 400/800's fixed map), its
 * RAM, the 130XE's extended banks, what it has built in (BASIC, the XEGS's game) and the
 * firmware it starts with. The TV system (PAL or NTSC) is the machine's choice, any model.
 * Atari's own ROMs are the user's (22 §7): the good dumps' SHA-1s, as app_rom_find takes
 * them; Altirra's are shipped.
 */
#ifndef EMU_ATARI_ATARI_MODEL_H
#define EMU_ATARI_ATARI_MODEL_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define ATARI_OS_SIZE      0x4000u   /* the XL's OS; the 400/800's 10 KB at its end */
#define ATARI_OS_800_SIZE  0x2800u
#define ATARI_BASIC_SIZE   0x2000u
#define ATARI_GAME_SIZE    0x2000u
#define ATARI_BANK_SIZE    0x4000u   /* the 130XE's extended banks, at 4000h */

#define ATARI_NTSC_HZ 1789773u       /* the CPU's clock: 14.318181 MHz / 8 */
#define ATARI_PAL_HZ  1773447u       /* 17.734475 MHz / 10 */

typedef enum AtariFamily {
    ATARI_XL,      /* the XL/XE and the XEGS: PORTB switches the OS, BASIC, the self-test */
    ATARI_800      /* the 400/800: RAM up to its size, the OS at D800h, BASIC a cartridge */
} AtariFamily;

/* The firmware's good dumps (lowercase SHA-1s, a space apart). */
extern const char ATARI_OS_XL_SHA1S[];    /* the XL/XE OS: revisions 2 (800XL), 4 (XEGS) */
extern const char ATARI_OS_800_SHA1S[];   /* the 400/800 OS-B, NTSC */
extern const char ATARI_BASIC_SHA1S[];    /* Atari BASIC, revision C */
extern const char ATARI_GAME_SHA1S[];     /* the XEGS's Missile Command */

/* Altirra's, shipped in data/atari (22 §7). */
#define ATARI_ALTIRRA_OS_XL  "altirraos_xl.rom"
#define ATARI_ALTIRRA_OS_800 "altirraos_800.rom"
#define ATARI_ALTIRRA_BASIC  "altirra_basic.rom"

typedef struct AtariModel {
    const char *id;            /* "800xl", for --machine */
    const char *name;          /* "Atari 800XL" */
    AtariFamily family;
    unsigned    ram_kb;        /* the main RAM: 64 on the XL/XE, 16-48 on the 400/800 */
    uint8_t     banks;         /* the 130XE's extended 16 KB banks (0: none) */
    bool        antic_banks;   /* ANTIC reaches the banks by itself (PORTB bit 5) */
    bool        basic;         /* BASIC built in (PORTB bit 1) */
    bool        game;          /* the XEGS's game (PORTB bit 6) */
    bool        right_slot;    /* the 800's second cartridge slot (8000h-9FFFh) */
} AtariModel;

extern const AtariModel atari_model_800xl;
extern const AtariModel atari_model_130xe;
extern const AtariModel atari_model_65xe;
extern const AtariModel atari_model_xegs;
extern const AtariModel atari_model_800;

/* The model of an id (case-insensitive), or NULL; the models in order (NULL past the last). */
const AtariModel *atari_model_find(const char *id);
const AtariModel *atari_model_at(unsigned index);

CORE_EXTERN_C_END

#endif /* EMU_ATARI_ATARI_MODEL_H */
