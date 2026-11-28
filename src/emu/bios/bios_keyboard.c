/*
 * emu/bios/bios_keyboard.c - INT 09h's translation of scan codes and
 * INT 16h, the keyboard services, with the AT's keyboard buffer and shift
 * states in the BIOS data area.
 *
 * Keys of the layout KEYB loaded (US after the POST; the others are the
 * differences in bios_layouts.c, with AltGr and dead keys), scan code
 * set 1 as the controller delivers it:
 * shift, Ctrl, Alt (left and right), Caps, Num and Scroll Lock, Insert,
 * the grey keys of the 101-key keyboard (E0h codes, given to the
 * extended functions with E0h in AL), F11 and F12, Alt with keypad digits,
 * Ctrl-Break (INT 1Bh), Print Screen (INT 05h) and Ctrl-Alt-Del (warm
 * reset).
 *
 * Limits: Pause does not suspend the program; a key with Alt or Ctrl gives
 * its US code, except letters a layout moves (by their letter); a dead
 * key followed by a key it does not compose with gives the accent, then
 * the key, without the beep of MS-DOS's KEYB; SysReq does not call INT 15h
 * (85h); the LEDs are kept in the data area but not sent to the keyboard;
 * a full buffer drops the key without a beep.
 */
#include "emu/bios/bios_internal.h"

/* Shift flags (data area 17h, 18h, 96h). */
enum {
    F_RSHIFT = 0x01, F_LSHIFT = 0x02, F_CTRL = 0x04, F_ALT = 0x08,
    F_SCROLL = 0x10, F_NUM = 0x20, F_CAPS = 0x40, F_INSERT = 0x80
};
enum { F2_LCTRL = 0x01, F2_LALT = 0x02 };   /* 18h; bits 4-7: lock keys held */
enum { F3_E1 = 0x01, F3_E0 = 0x02, F3_RCTRL = 0x04, F3_RALT = 0x08, F3_101 = 0x10 };

enum { COL_NORMAL, COL_SHIFT, COL_CTRL, COL_ALT };

/* Scan code -> key code (scan code << 8 | character) with no modifier,
 * shift, Ctrl and Alt; 0: no key. */
static const uint16_t KEYS[0x59][4] = {
    [0x01] = { 0x011B, 0x011B, 0x011B, 0x0100 },
    [0x02] = { 0x0231, 0x0221, 0x0000, 0x7800 }, [0x03] = { 0x0332, 0x0340, 0x0300, 0x7900 },
    [0x04] = { 0x0433, 0x0423, 0x0000, 0x7A00 }, [0x05] = { 0x0534, 0x0524, 0x0000, 0x7B00 },
    [0x06] = { 0x0635, 0x0625, 0x0000, 0x7C00 }, [0x07] = { 0x0736, 0x075E, 0x071E, 0x7D00 },
    [0x08] = { 0x0837, 0x0826, 0x0000, 0x7E00 }, [0x09] = { 0x0938, 0x092A, 0x0000, 0x7F00 },
    [0x0A] = { 0x0A39, 0x0A28, 0x0000, 0x8000 }, [0x0B] = { 0x0B30, 0x0B29, 0x0000, 0x8100 },
    [0x0C] = { 0x0C2D, 0x0C5F, 0x0C1F, 0x8200 }, [0x0D] = { 0x0D3D, 0x0D2B, 0x0000, 0x8300 },
    [0x0E] = { 0x0E08, 0x0E08, 0x0E7F, 0x0E00 }, [0x0F] = { 0x0F09, 0x0F00, 0x9400, 0xA500 },
    [0x10] = { 0x1071, 0x1051, 0x1011, 0x1000 }, [0x11] = { 0x1177, 0x1157, 0x1117, 0x1100 },
    [0x12] = { 0x1265, 0x1245, 0x1205, 0x1200 }, [0x13] = { 0x1372, 0x1352, 0x1312, 0x1300 },
    [0x14] = { 0x1474, 0x1454, 0x1414, 0x1400 }, [0x15] = { 0x1579, 0x1559, 0x1519, 0x1500 },
    [0x16] = { 0x1675, 0x1655, 0x1615, 0x1600 }, [0x17] = { 0x1769, 0x1749, 0x1709, 0x1700 },
    [0x18] = { 0x186F, 0x184F, 0x180F, 0x1800 }, [0x19] = { 0x1970, 0x1950, 0x1910, 0x1900 },
    [0x1A] = { 0x1A5B, 0x1A7B, 0x1A1B, 0x1A00 }, [0x1B] = { 0x1B5D, 0x1B7D, 0x1B1D, 0x1B00 },
    [0x1C] = { 0x1C0D, 0x1C0D, 0x1C0A, 0x1C00 },
    [0x1E] = { 0x1E61, 0x1E41, 0x1E01, 0x1E00 }, [0x1F] = { 0x1F73, 0x1F53, 0x1F13, 0x1F00 },
    [0x20] = { 0x2064, 0x2044, 0x2004, 0x2000 }, [0x21] = { 0x2166, 0x2146, 0x2106, 0x2100 },
    [0x22] = { 0x2267, 0x2247, 0x2207, 0x2200 }, [0x23] = { 0x2368, 0x2348, 0x2308, 0x2300 },
    [0x24] = { 0x246A, 0x244A, 0x240A, 0x2400 }, [0x25] = { 0x256B, 0x254B, 0x250B, 0x2500 },
    [0x26] = { 0x266C, 0x264C, 0x260C, 0x2600 }, [0x27] = { 0x273B, 0x273A, 0x0000, 0x2700 },
    [0x28] = { 0x2827, 0x2822, 0x0000, 0x2800 }, [0x29] = { 0x2960, 0x297E, 0x0000, 0x2900 },
    [0x2B] = { 0x2B5C, 0x2B7C, 0x2B1C, 0x2B00 },
    [0x2C] = { 0x2C7A, 0x2C5A, 0x2C1A, 0x2C00 }, [0x2D] = { 0x2D78, 0x2D58, 0x2D18, 0x2D00 },
    [0x2E] = { 0x2E63, 0x2E43, 0x2E03, 0x2E00 }, [0x2F] = { 0x2F76, 0x2F56, 0x2F16, 0x2F00 },
    [0x30] = { 0x3062, 0x3042, 0x3002, 0x3000 }, [0x31] = { 0x316E, 0x314E, 0x310E, 0x3100 },
    [0x32] = { 0x326D, 0x324D, 0x320D, 0x3200 }, [0x33] = { 0x332C, 0x333C, 0x0000, 0x3300 },
    [0x34] = { 0x342E, 0x343E, 0x0000, 0x3400 }, [0x35] = { 0x352F, 0x353F, 0x0000, 0x3500 },
    [0x37] = { 0x372A, 0x372A, 0x9600, 0x3700 }, [0x39] = { 0x3920, 0x3920, 0x3920, 0x3920 },
    [0x3B] = { 0x3B00, 0x5400, 0x5E00, 0x6800 }, [0x3C] = { 0x3C00, 0x5500, 0x5F00, 0x6900 },
    [0x3D] = { 0x3D00, 0x5600, 0x6000, 0x6A00 }, [0x3E] = { 0x3E00, 0x5700, 0x6100, 0x6B00 },
    [0x3F] = { 0x3F00, 0x5800, 0x6200, 0x6C00 }, [0x40] = { 0x4000, 0x5900, 0x6300, 0x6D00 },
    [0x41] = { 0x4100, 0x5A00, 0x6400, 0x6E00 }, [0x42] = { 0x4200, 0x5B00, 0x6500, 0x6F00 },
    [0x43] = { 0x4300, 0x5C00, 0x6600, 0x7000 }, [0x44] = { 0x4400, 0x5D00, 0x6700, 0x7100 },
    [0x47] = { 0x4700, 0x4737, 0x7700, 0x0000 }, [0x48] = { 0x4800, 0x4838, 0x8D00, 0x0000 },
    [0x49] = { 0x4900, 0x4939, 0x8400, 0x0000 }, [0x4A] = { 0x4A2D, 0x4A2D, 0x8E00, 0x4A00 },
    [0x4B] = { 0x4B00, 0x4B34, 0x7300, 0x0000 }, [0x4C] = { 0x4C00, 0x4C35, 0x8F00, 0x0000 },
    [0x4D] = { 0x4D00, 0x4D36, 0x7400, 0x0000 }, [0x4E] = { 0x4E2B, 0x4E2B, 0x9000, 0x4E00 },
    [0x4F] = { 0x4F00, 0x4F31, 0x7500, 0x0000 }, [0x50] = { 0x5000, 0x5032, 0x9100, 0x0000 },
    [0x51] = { 0x5100, 0x5133, 0x7600, 0x0000 }, [0x52] = { 0x5200, 0x5230, 0x9200, 0x0000 },
    [0x53] = { 0x5300, 0x532E, 0x9300, 0x0000 },
    [0x57] = { 0x8500, 0x8700, 0x8900, 0x8B00 }, [0x58] = { 0x8600, 0x8800, 0x8A00, 0x8C00 },
};

/* The grey keys (after E0h): their codes carry E0h where the keypad's
 * have a character or 00h. */
static const uint16_t GREY_KEYS[0x54][4] = {
    [0x1C] = { 0xE00D, 0xE00D, 0xE00A, 0xA600 }, [0x35] = { 0xE02F, 0xE02F, 0x9500, 0xA400 },
    [0x47] = { 0x47E0, 0x47E0, 0x77E0, 0x9700 }, [0x48] = { 0x48E0, 0x48E0, 0x8DE0, 0x9800 },
    [0x49] = { 0x49E0, 0x49E0, 0x84E0, 0x9900 }, [0x4B] = { 0x4BE0, 0x4BE0, 0x73E0, 0x9B00 },
    [0x4D] = { 0x4DE0, 0x4DE0, 0x74E0, 0x9D00 }, [0x4F] = { 0x4FE0, 0x4FE0, 0x75E0, 0x9F00 },
    [0x50] = { 0x50E0, 0x50E0, 0x91E0, 0xA000 }, [0x51] = { 0x51E0, 0x51E0, 0x76E0, 0xA100 },
    [0x52] = { 0x52E0, 0x52E0, 0x92E0, 0xA200 }, [0x53] = { 0x53E0, 0x53E0, 0x93E0, 0xA300 },
};

/* Keypad digits for Alt + digits (see is_keypad_digit). */
static const uint8_t KEYPAD_DIGIT[0x53] = {
    [0x47] = 7, [0x48] = 8, [0x49] = 9, [0x4B] = 4, [0x4C] = 5, [0x4D] = 6,
    [0x4F] = 1, [0x50] = 2, [0x51] = 3, [0x52] = 0,
};

static bool is_keypad_digit(unsigned code)
{
    return code >= 0x47 && code <= 0x52 && code != 0x4A && code != 0x4E;
}

static bool is_letter(unsigned code)
{
    return (code >= 0x10 && code <= 0x19) || (code >= 0x1E && code <= 0x26) ||
           (code >= 0x2C && code <= 0x32);
}

/* ---- Buffer ------------------------------------------------------------- */

static unsigned next_slot(const Bios *b, unsigned at)
{
    at += 2;
    return at >= bios_bda16(b, BDA_KBD_END) ? bios_bda16(b, BDA_KBD_START) : at;
}

static bool buffer_put(Bios *b, uint16_t key)
{
    unsigned tail = bios_bda16(b, BDA_KBD_TAIL), next = next_slot(b, tail);
    if (next == bios_bda16(b, BDA_KBD_HEAD)) {
        return false;   /* full */
    }
    x86_cpu_poke16(b->cpu, BDA_BASE + tail, key);
    bios_set_bda16(b, BDA_KBD_TAIL, next);
    return true;
}

static bool buffer_peek(const Bios *b, uint16_t *key)
{
    unsigned head = bios_bda16(b, BDA_KBD_HEAD);
    if (head == bios_bda16(b, BDA_KBD_TAIL)) {
        return false;
    }
    *key = x86_cpu_peek16(b->cpu, BDA_BASE + head);
    return true;
}

static void buffer_drop(Bios *b)
{
    bios_set_bda16(b, BDA_KBD_HEAD, next_slot(b, bios_bda16(b, BDA_KBD_HEAD)));
}

void bios_keyboard_init(Bios *b)
{
    bios_set_bda16(b, BDA_KBD_START, BDA_KBD_BUFFER);
    bios_set_bda16(b, BDA_KBD_END, BDA_KBD_BUFFER + 32);
    bios_set_bda16(b, BDA_KBD_HEAD, BDA_KBD_BUFFER);
    bios_set_bda16(b, BDA_KBD_TAIL, BDA_KBD_BUFFER);
    bios_set_bda8(b, BDA_KBD_FLAGS, 0);
    bios_set_bda8(b, BDA_KBD_FLAGS2, 0);
    bios_set_bda8(b, BDA_KBD_FLAGS3, F3_101);
    bios_set_bda8(b, BDA_KBD_LEDS, 0);
    b->layout = bios_layout_at(0);   /* US: KEYB is gone with the DOS */
    b->dead = 0;
}

/* ---- Layouts ------------------------------------------------------------ */

/* The column of the key tables for `code` with the current shift state. */
static unsigned column(unsigned flags, unsigned code, bool grey)
{
    bool shift = (flags & (F_LSHIFT | F_RSHIFT)) != 0;
    if (flags & F_ALT) {
        return COL_ALT;
    }
    if (flags & F_CTRL) {
        return COL_CTRL;
    }
    if (!grey && is_letter(code) && (flags & F_CAPS)) {
        shift = !shift;
    }
    if (!grey && (is_keypad_digit(code) || code == 0x53) && (flags & F_NUM)) {
        shift = !shift;
    }
    return shift ? COL_SHIFT : COL_NORMAL;
}


/* AltGr: right Alt, or Ctrl with Alt, on a layout that has it. */
static bool altgr_held(const Bios *b, unsigned flags)
{
    return b->layout->altgr && ((bios_bda8(b, BDA_KBD_FLAGS3) & F3_RALT) ||
                                ((flags & F_CTRL) && (flags & F_ALT)));
}

/* The US key whose code gives `ch` without or with shift (*shift); 0 if none. */
static unsigned us_code(uint8_t ch, bool *shift)
{
    unsigned code;
    for (code = 0x01; code <= 0x39; code++) {
        if ((KEYS[code][COL_NORMAL] & 0xFF) == ch || (KEYS[code][COL_SHIFT] & 0xFF) == ch) {
            *shift = (KEYS[code][COL_NORMAL] & 0xFF) != ch;
            return code;
        }
    }
    return 0;
}

/* The key code of the key `code` (not a grey one) with the shift state
 * `flags`: the layout's own, or the US table's; 0: none. A dead key gives
 * 0 and its BIOS_DK_* in *dead. */
static uint16_t layout_code(Bios *b, unsigned code, unsigned flags, unsigned *dead)
{
    const BiosLayoutKey *k = bios_layout_key(b->layout, code);
    unsigned ch;
    *dead = 0;
    if (k == NULL || (!(altgr_held(b, flags) && k->altgr != 0) && (flags & (F_ALT | F_CTRL)))) {
        bool shift;
        if (k != NULL && k->letter && k->normal >= 'a' && k->normal <= 'z') {
            /* a moved letter: Alt gives the letter's US code, Ctrl its control code */
            return (flags & F_ALT) ? (uint16_t)(us_code((uint8_t)k->normal, &shift) << 8)
                                   : (uint16_t)(code << 8 | (k->normal & 0x1F));
        }
        return code < CORE_ARRAY_COUNT(KEYS) ? KEYS[code][column(flags, code, false)] : 0;
    }
    if (altgr_held(b, flags)) {
        ch = k->altgr;
    } else {
        bool shift = (flags & (F_LSHIFT | F_RSHIFT)) != 0;
        if (k->letter && (flags & F_CAPS)) {
            shift = !shift;
        }
        ch = shift ? k->shift : k->normal;
    }
    if (ch >= BIOS_DK_FIRST) {
        *dead = ch;
        return 0;
    }
    return ch != 0 ? (uint16_t)(code << 8 | ch) : 0;
}

/* Puts a key in the buffer through the dead key pressed before it: the
 * composed character, the accent alone for space, or the accent and the
 * key; a dead key waits for the next one. */
static void put_typed(Bios *b, uint16_t key, unsigned dead, unsigned code)
{
    unsigned pending = b->dead;
    uint16_t accent = (uint16_t)(b->dead_code << 8 |
                                 (pending != 0 ? bios_dead_spacing(pending) : 0));
    uint8_t ch = (uint8_t)key, composed;
    if (dead != 0) {
        if (pending != 0) {   /* two dead keys: both accents */
            buffer_put(b, accent);
            buffer_put(b, (uint16_t)(code << 8 | bios_dead_spacing(dead)));
            b->dead = 0;
        } else {
            b->dead = (uint16_t)dead;
            b->dead_code = (uint8_t)code;
        }
        return;
    }
    if (key == 0) {
        return;
    }
    b->dead = 0;
    if (pending != 0 && ch >= 0x20) {
        if (ch == ' ') {
            buffer_put(b, accent);
            return;
        }
        composed = bios_dead_compose(pending, ch);
        if (composed != 0) {
            buffer_put(b, (uint16_t)((key & 0xFF00) | composed));
            return;
        }
        buffer_put(b, accent);
    }
    buffer_put(b, key);
}

/* ---- INT 09h ------------------------------------------------------------ */

/* A lock key: toggles on the first make, not on repeats. */
static void lock_key(Bios *b, uint8_t flag, bool release)
{
    unsigned held = bios_bda8(b, BDA_KBD_FLAGS2);
    uint8_t held_bit = flag;   /* 18h keeps the held lock keys in the same bits */
    if (release) {
        bios_set_bda8(b, BDA_KBD_FLAGS2, held & ~held_bit);
        return;
    }
    if (!(held & held_bit)) {
        bios_set_bda8(b, BDA_KBD_FLAGS, bios_bda8(b, BDA_KBD_FLAGS) ^ flag);
        bios_set_bda8(b, BDA_KBD_FLAGS2, held | held_bit);
        bios_set_bda8(b, BDA_KBD_LEDS, (bios_bda8(b, BDA_KBD_FLAGS) >> 4) & 7);
    }
}

/* Shift, Ctrl and Alt; returns true if `code` was one. */
static bool modifier(Bios *b, unsigned code, bool grey, bool release)
{
    unsigned f = bios_bda8(b, BDA_KBD_FLAGS), f2 = bios_bda8(b, BDA_KBD_FLAGS2);
    unsigned f3 = bios_bda8(b, BDA_KBD_FLAGS3);
    unsigned bit;
    switch (code) {
    case 0x2A: bit = F_LSHIFT; f = release ? f & ~bit : f | bit; break;
    case 0x36: bit = F_RSHIFT; f = release ? f & ~bit : f | bit; break;
    case 0x1D:
        if (grey) {
            f3 = release ? f3 & ~(unsigned)F3_RCTRL : f3 | F3_RCTRL;
        } else {
            f2 = release ? f2 & ~(unsigned)F2_LCTRL : f2 | F2_LCTRL;
        }
        f = (f2 & F2_LCTRL) || (f3 & F3_RCTRL) ? f | F_CTRL : f & ~(unsigned)F_CTRL;
        break;
    case 0x38:
        if (grey) {
            f3 = release ? f3 & ~(unsigned)F3_RALT : f3 | F3_RALT;
        } else {
            f2 = release ? f2 & ~(unsigned)F2_LALT : f2 | F2_LALT;
        }
        f = (f2 & F2_LALT) || (f3 & F3_RALT) ? f | F_ALT : f & ~(unsigned)F_ALT;
        if (release && !(f & F_ALT) && bios_bda8(b, BDA_ALT_INPUT) != 0) {
            buffer_put(b, bios_bda8(b, BDA_ALT_INPUT));   /* Alt + keypad digits */
            bios_set_bda8(b, BDA_ALT_INPUT, 0);
        }
        break;
    default:
        return false;
    }
    bios_set_bda8(b, BDA_KBD_FLAGS, f);
    bios_set_bda8(b, BDA_KBD_FLAGS2, f2);
    bios_set_bda8(b, BDA_KBD_FLAGS3, f3);
    return true;
}

void bios_key(Bios *b, X86State *s)
{
    unsigned sc = bios_r8(s, X86_AL), code = sc & 0x7F;
    unsigned f3 = bios_bda8(b, BDA_KBD_FLAGS3), flags;
    bool release = (sc & 0x80) != 0, grey = (f3 & F3_E0) != 0;
    uint16_t key;
    bios_set_r8(s, X86_AH, 0);
    if (sc == 0xE0 || sc == 0xE1) {
        bios_set_bda8(b, BDA_KBD_FLAGS3, f3 | (sc == 0xE0 ? F3_E0 : F3_E1));
        return;
    }
    bios_set_bda8(b, BDA_KBD_FLAGS3, f3 & ~(unsigned)(F3_E0 | ((code == 0x45) ? F3_E1 : 0)));
    if ((f3 & F3_E1) || sc == 0x00 || sc == 0xFA || sc == 0xFE || sc == 0xEE || sc == 0xFF ||
        (grey && (code == 0x2A || code == 0x36))) {
        return;   /* Pause, keyboard answers, the fake shifts around grey keys (AAh, its
                   * self-test answer, is also left shift released, and taken as that) */
    }
    if (modifier(b, code, grey, release)) {
        return;
    }
    flags = bios_bda8(b, BDA_KBD_FLAGS);
    switch (code) {
    case 0x3A: lock_key(b, F_CAPS, release); return;
    case 0x45: if (!(flags & F_CTRL)) { lock_key(b, F_NUM, release); } return;
    case 0x46:
        if ((flags & F_CTRL) || grey) {
            if (!release) {   /* Ctrl-Break */
                bios_set_bda16(b, BDA_KBD_HEAD, bios_bda16(b, BDA_KBD_TAIL));
                bios_set_bda8(b, BDA_BREAK, 0x80);
                buffer_put(b, 0x0000);
                bios_set_r8(s, X86_AH, BIOS_KEY_CALL_1B);
            }
        } else {
            lock_key(b, F_SCROLL, release);
        }
        return;
    default: break;
    }
    if (release) {
        if (code == 0x52) {
            bios_set_bda8(b, BDA_KBD_FLAGS2, bios_bda8(b, BDA_KBD_FLAGS2) & ~(unsigned)F_INSERT);
        }
        return;
    }
    if (grey && code == 0x37) {
        bios_set_r8(s, X86_AH, BIOS_KEY_CALL_05);   /* Print Screen */
        return;
    }
    if (code == 0x53 && (flags & F_CTRL) && (flags & F_ALT)) {
        bios_set_bda16(b, BDA_RESET_FLAG, 0x1234);   /* warm reset */
        pc_machine_reset_cpu(b->m);
        return;
    }
    if ((flags & F_ALT) && !grey && is_keypad_digit(code)) {
        bios_set_bda8(b, BDA_ALT_INPUT, bios_bda8(b, BDA_ALT_INPUT) * 10u + KEYPAD_DIGIT[code]);
        return;
    }
    if (code == 0x52 && column(flags, code, grey) == COL_NORMAL &&
        !(bios_bda8(b, BDA_KBD_FLAGS2) & F_INSERT)) {
        bios_set_bda8(b, BDA_KBD_FLAGS, flags ^ F_INSERT);
        bios_set_bda8(b, BDA_KBD_FLAGS2, bios_bda8(b, BDA_KBD_FLAGS2) | F_INSERT);
    }
    if (grey) {
        key = code < CORE_ARRAY_COUNT(GREY_KEYS) ? GREY_KEYS[code][column(flags, code, true)] : 0;
        if (key != 0) {
            buffer_put(b, key);
        }
        return;
    }
    {
        unsigned dead;
        key = layout_code(b, code, flags, &dead);
        put_typed(b, key, dead, code);
    }
}

/* ---- INT 16h ------------------------------------------------------------ */

/* A key as the functions of the 83-key keyboard give it: grey keys as
 * their keypad twins; false for keys those functions do not know. */
static bool classic(uint16_t *key)
{
    unsigned scan = *key >> 8, ch = *key & 0xFF;
    if (scan == 0xE0) {
        scan = ch == 0x2F ? 0x35 : 0x1C;   /* keypad '/' and Enter */
    } else if (ch == 0xE0 && scan != 0) {
        ch = 0;
    }
    *key = (uint16_t)(scan << 8 | ch);
    return scan <= 0x84 || *key == 0;
}

/* The next key for function `ah` (00h/01h drop the keys they do not know). */
static bool next_key(Bios *b, unsigned ah, uint16_t *key)
{
    while (buffer_peek(b, key)) {
        if (ah >= 0x10 || classic(key)) {
            return true;
        }
        buffer_drop(b);
    }
    return false;
}

BiosResult bios_int16(Bios *b, X86State *s, bool again)
{
    unsigned ah = bios_r8(s, X86_AH);
    uint16_t key;
    CORE_UNUSED(again);
    switch (ah) {
    case 0x00:
    case 0x10:
        if (!next_key(b, ah, &key)) {
            return BIOS_WAIT;
        }
        buffer_drop(b);
        bios_set_r16(s, X86_EAX, key);
        break;
    case 0x01:
    case 0x11:
        if (next_key(b, ah, &key)) {
            bios_set_r16(s, X86_EAX, key);
            bios_return_flags(b, s, X86_FLAG_ZF, 0);
        } else {
            bios_return_flags(b, s, X86_FLAG_ZF, X86_FLAG_ZF);
        }
        break;
    case 0x02:
        bios_set_r8(s, X86_AL, bios_bda8(b, BDA_KBD_FLAGS));
        break;
    case 0x12: {
        unsigned f2 = bios_bda8(b, BDA_KBD_FLAGS2), f3 = bios_bda8(b, BDA_KBD_FLAGS3);
        bios_set_r8(s, X86_AL, bios_bda8(b, BDA_KBD_FLAGS));
        bios_set_r8(s, X86_AH, (f2 & 0x73) | ((f3 & F3_RCTRL) ? 0x04 : 0) |
                                 ((f3 & F3_RALT) ? 0x08 : 0));
        break;
    }
    case 0x05:
        bios_set_r8(s, X86_AL, buffer_put(b, (uint16_t)bios_r16(s, X86_ECX)) ? 0 : 1);
        break;
    case 0x09:
        bios_set_r8(s, X86_AL, 0x20);   /* functions 10h-12h */
        break;
    case 0x0A:
        bios_set_r16(s, X86_EBX, 0x41AB);   /* MF2 keyboard, translated */
        break;
    default:
        break;   /* 03h typematic and others: nothing to do */
    }
    return BIOS_DONE;
}

/* ---- Typing ------------------------------------------------------------ */

enum { M_SHIFT = 1, M_CTRL = 2, M_ALTGR = 4 };

typedef struct Stroke {
    uint8_t code;
    uint8_t mods;
} Stroke;

/* The key that gives `ch` at once under `l` (no dead key). */
static bool stroke_of(const BiosLayout *l, uint8_t ch, Stroke *out)
{
    size_t i;
    unsigned code;
    bool shift;
    for (i = 0; i < l->count; i++) {
        const BiosLayoutKey *k = &l->keys[i];
        if (k->normal == ch || k->shift == ch || k->altgr == ch) {
            out->code = k->code;
            out->mods = k->normal == ch ? 0 : k->shift == ch ? M_SHIFT : M_ALTGR;
            return true;
        }
    }
    code = us_code(ch, &shift);
    if (code != 0 && bios_layout_key(l, code) == NULL) {
        out->code = (uint8_t)code;
        out->mods = shift ? M_SHIFT : 0;
        return true;
    }
    if (ch >= 0x01 && ch <= 0x1A && stroke_of(l, (uint8_t)('a' + ch - 1), out)) {
        out->mods = M_CTRL;   /* Ctrl and the letter */
        return true;
    }
    return false;
}

/* The keys that give `ch` under `l`: one, or a dead key and the next; how many. */
static size_t strokes_of(const BiosLayout *l, uint8_t ch, Stroke out[2])
{
    size_t i, c;
    if (stroke_of(l, ch, &out[0])) {
        return 1;
    }
    for (i = 0; i < l->count; i++) {
        const BiosLayoutKey *k = &l->keys[i];
        const uint16_t cols[3] = { k->normal, k->shift, k->altgr };
        static const uint8_t MODS[3] = { 0, M_SHIFT, M_ALTGR };
        for (c = 0; c < 3; c++) {
            uint8_t base;
            if (cols[c] < BIOS_DK_FIRST) {
                continue;
            }
            base = bios_dead_spacing(cols[c]) == ch ? ' ' : bios_dead_base(cols[c], ch);
            if (base != 0 && stroke_of(l, base, &out[1])) {
                out[0].code = k->code;
                out[0].mods = MODS[c];
                return 2;
            }
        }
    }
    return 0;
}

/* A stroke's set 1 codes: its modifiers pressed, the key, the modifiers released. */
/* The bytes that press a stroke's key (its modifiers first). */
static uint8_t press_codes(const Stroke *st, uint8_t *codes)
{
    uint8_t n = 0;
    if (st->mods & M_SHIFT) {
        codes[n++] = 0x2A;
    }
    if (st->mods & M_CTRL) {
        codes[n++] = 0x1D;
    }
    if (st->mods & M_ALTGR) {
        codes[n++] = 0xE0;
        codes[n++] = 0x38;
    }
    codes[n++] = st->code;
    return n;
}

/* The bytes that release it (its modifiers last). */
static uint8_t release_codes(const Stroke *st, uint8_t *codes)
{
    uint8_t n = 0;
    codes[n++] = (uint8_t)(st->code | 0x80);
    if (st->mods & M_ALTGR) {
        codes[n++] = 0xE0;
        codes[n++] = 0xB8;
    }
    if (st->mods & M_CTRL) {
        codes[n++] = 0x9D;
    }
    if (st->mods & M_SHIFT) {
        codes[n++] = 0xAA;
    }
    return n;
}

/* A typed key is held as a person holds it, and let go a while before the next: a program
 * that looks at which keys are down (its own INT 09h) a few times a second sees each one. */
#define TYPED_HOLD_DIVISOR 16   /* held 1/16 s */
#define TYPED_GAP_DIVISOR  32   /* then up 1/32 s */

/* The character's next press or release; idle after the gap that follows its last. */
static void type_next(void *user, EmuTime when)
{
    Bios    *b = (Bios *)user;
    unsigned step = b->typed_step;
    CORE_UNUSED(when);
    if (step >= b->typed_steps) {
        b->typed_steps = b->typed_step = 0;
        return;
    }
    pc_kbc_keys(&b->m->kbc, b->typed[step], b->typed_len[step]);
    b->typed_step++;
    emu_sched_at(&b->m->sched, b->typed_event,
                 pc_machine_now(b->m) +
                     b->m->config.cpu_hz / (step % 2 == 0 ? TYPED_HOLD_DIVISOR
                                                          : TYPED_GAP_DIVISOR));
}

void bios_typing_init(Bios *b)
{
    b->typed_event = emu_sched_add(&b->m->sched, "typed key", type_next, b);
    b->typed_steps = b->typed_step = 0;
}

void bios_typing_stop(Bios *b)
{
    emu_sched_cancel(&b->m->sched, b->typed_event);
    b->typed_steps = b->typed_step = 0;
}

bool bios_type(Bios *b, uint8_t ascii)
{
    unsigned head = bios_bda16(b, BDA_KBD_HEAD), tail = bios_bda16(b, BDA_KBD_TAIL);
    unsigned size = bios_bda16(b, BDA_KBD_END) - bios_bda16(b, BDA_KBD_START);
    unsigned keys;
    Stroke strokes[2];
    size_t count, i;
    if (b->typed_steps != 0 || size == 0 || size > 0x100) {
        return false;   /* still typing the last one; before the POST made the buffer */
    }
    keys = ((tail + size - head) % size) / 2u;
    if (pc_kbc_pending(&b->m->kbc) > 0 || keys + 2 >= size / 2u) {
        return false;
    }
    count = strokes_of(b->layout, ascii == '\n' ? '\r' : ascii, strokes);
    if (count == 0) {
        return false;
    }
    for (i = 0; i < count; i++) {
        b->typed_len[2 * i] = press_codes(&strokes[i], b->typed[2 * i]);
        b->typed_len[2 * i + 1] = release_codes(&strokes[i], b->typed[2 * i + 1]);
    }
    b->typed_steps = (unsigned)(2 * count);
    b->typed_step = 0;
    type_next(b, pc_machine_now(b->m));
    return true;
}
