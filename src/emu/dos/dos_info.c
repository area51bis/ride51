/*
 * emu/dos/dos_info.c - The DOS's tables and the services that read or set
 * them: List of Lists, devices, drive parameters, country, date and time,
 * vectors, version, and the rest of the small functions.
 *
 * The date is kept in days, as DOS keeps it; the time of day is the
 * BIOS's tick count. At boot both come from the real-time clock, and
 * setting them (INT 21h/2Bh, 2Dh) sets the BIOS's count and the clock
 * through INT 1Ah, as DOS 3.3 and later do.
 *
 * Limits: one country (United States, code page 437); INT 25h and 26h
 * (absolute disk access) report the drive not ready; no network.
 */
#include "core/date.h"
#include "emu/dos/dos_internal.h"

#include "emu/pc/pc_rtc.h"

#include <string.h>

#define SECONDS_1980 315532800   /* 1980-01-01 since 1970-01-01 */
#define TICKS_PER_DAY 0x1800B0u
#define BDA_TICKS    0x46Cu
#define BDA_MIDNIGHT 0x470u

/* ---- Tables ---------------------------------------------------------------- */

static const uint8_t COUNTRY[34] = {
    0x00, 0x00,                     /* date format: month day year */
    '$', 0, 0, 0, 0,                /* currency */
    ',', 0, '.', 0, '-', 0, ':', 0, /* thousands, decimal, date and time separators */
    0x00,                           /* currency before, no space */
    2,                              /* digits after the decimal separator */
    0x00,                           /* 12-hour clock */
    0, 0, 0, 0,                     /* case map routine: set at init */
    ',', 0,                         /* list separator */
};

/* Capitals of characters 80h-FFh in code page 437, as DOS maps them. */
static const uint8_t UPPER_80[0x30] = {
    0x80, 0x9A, 0x45, 0x41, 0x8E, 0x41, 0x8F, 0x80, 0x45, 0x45, 0x45, 0x49, 0x49, 0x49, 0x8E, 0x8F,
    0x90, 0x92, 0x92, 0x4F, 0x99, 0x4F, 0x55, 0x55, 0x59, 0x99, 0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0x9F,
    0x41, 0x49, 0x4F, 0x55, 0xA5, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF,
};

static const char ILLEGAL[] = ".\"/\\[]:|<>+=;,";

static uint8_t upper_of(uint8_t c)
{
    if (c >= 'a' && c <= 'z') {
        return (uint8_t)(c - 'a' + 'A');
    }
    return c >= 0x80 && c < 0xB0 ? UPPER_80[c - 0x80] : c;
}

typedef struct Device {
    const char *name;
    uint16_t    attr;
} Device;

/* The chain after NUL: CON, AUX, PRN, CLOCK$, COM1, LPT1 (the order of
 * the headers at DG_DEVICES). */
static const Device DEVICES[] = {
    { "CON", 0x8013 }, { "AUX", 0x8000 }, { "PRN", 0xA040 },
    { "CLOCK$", 0x8008 }, { "COM1", 0x8000 }, { "LPT1", 0xA040 },
};

static void put_device(Dos *d, unsigned offset, const char *name, uint16_t attr, uint32_t next)
{
    uint32_t at = dos_linear(DOS_SEG, offset);
    char padded[8];
    size_t n = strlen(name);
    memset(padded, ' ', sizeof(padded));
    memcpy(padded, name, n);
    dos_poke32(d, at, next);
    dos_poke16(d, at + 4, attr);
    dos_poke16(d, at + 6, DG_RETF);
    dos_poke16(d, at + 8, DG_RETF);
    dos_write_guest(d, at + 10, padded, 8);
}

static uint32_t far_dos(unsigned offset)
{
    return (uint32_t)DOS_SEG << 16 | offset;
}

static void put_tables(Dos *d)
{
    uint32_t base = dos_linear(DOS_SEG, 0);
    uint8_t table[256];
    unsigned i;
    dos_fill_guest(d, base, 0, DG_SFT);
    dos_poke8(d, base + DG_RETF, 0xCB);
    /* country */
    dos_write_guest(d, base + DG_COUNTRY, COUNTRY, sizeof(COUNTRY));
    dos_poke16(d, base + DG_COUNTRY + 0x12, DR_CASE_MAP);
    dos_poke16(d, base + DG_COUNTRY + 0x14, BIOS_SEG);
    /* capitals, for text and for file names */
    for (i = 0; i < 0x80; i++) {
        table[i] = upper_of((uint8_t)(0x80 + i));
    }
    dos_poke16(d, base + DG_UPCASE, 0x80);
    dos_write_guest(d, base + DG_UPCASE + 2, table, 0x80);
    dos_poke16(d, base + DG_FUPCASE, 0x80);
    dos_write_guest(d, base + DG_FUPCASE + 2, table, 0x80);
    /* file name terminators */
    {
        /* size; 1; allowed 00h-FFh; 0; excluded 00h-20h; 2; the illegal ones */
        uint8_t t[10] = { 8 + sizeof(ILLEGAL) - 1, 0, 1, 0x00, 0xFF, 0, 0x00, 0x20, 2,
                          sizeof(ILLEGAL) - 1 };
        dos_write_guest(d, base + DG_TERMINATORS, t, sizeof(t));
        dos_write_guest(d, base + DG_TERMINATORS + 10, ILLEGAL, sizeof(ILLEGAL) - 1);
    }
    /* collating sequence: by code */
    for (i = 0; i < 256; i++) {
        table[i] = upper_of((uint8_t)i);
    }
    dos_poke16(d, base + DG_COLLATE, 256);
    dos_write_guest(d, base + DG_COLLATE + 2, table, 256);
}

static void put_lol(Dos *d)
{
    uint32_t lol = dos_linear(DOS_SEG, DG_LOL);
    unsigned i;
    dos_poke32(d, lol + 0x00, far_dos(DG_DPB));
    dos_poke32(d, lol + 0x04, far_dos(DG_SFT));
    dos_poke32(d, lol + 0x08, far_dos(DG_DEVICES + 3 * 18));   /* CLOCK$ */
    dos_poke32(d, lol + 0x0C, far_dos(DG_DEVICES));            /* CON */
    dos_poke16(d, lol + 0x10, 512);
    dos_poke32(d, lol + 0x12, 0xFFFFFFFFu);
    dos_poke32(d, lol + 0x16, far_dos(DG_CDS));
    dos_poke32(d, lol + 0x1A, 0xFFFFFFFFu);
    dos_poke8(d, lol + 0x20, DOS_DRIVES);
    dos_poke8(d, lol + 0x21, DOS_DRIVES);
    if (d->emm.active) {   /* the EMM's driver, loaded first by CONFIG.SYS */
        dos_ems_put_device(d, far_dos(DG_DEVICES));
        put_device(d, DG_LOL + 0x22, "NUL", 0x8004, far_dos(DG_EMM));
    } else {
        put_device(d, DG_LOL + 0x22, "NUL", 0x8004, far_dos(DG_DEVICES));
    }
    for (i = 0; i < CORE_ARRAY_COUNT(DEVICES); i++) {
        bool last = i + 1 == CORE_ARRAY_COUNT(DEVICES);
        put_device(d, DG_DEVICES + i * 18u, DEVICES[i].name, DEVICES[i].attr,
                   last ? 0xFFFFFFFFu : far_dos(DG_DEVICES + (i + 1) * 18u));
    }
    dos_poke16(d, lol + 0x3F, 1);    /* BUFFERS */
    dos_poke8(d, lol + 0x43, 3);     /* booted from C: */
    dos_poke8(d, lol + 0x44, 1);     /* 386 or later */
}

/* Drive Parameter Blocks: a 2 GB disk with 32 KB clusters per drive. */
static void put_dpbs(Dos *d)
{
    unsigned i;
    for (i = 0; i < DOS_DRIVES; i++) {
        uint32_t at = dos_linear(DOS_SEG, DG_DPB + i * DOS_DPB_SIZE);
        bool last = i + 1 == DOS_DRIVES;
        dos_poke8(d, at + 0x00, i);
        dos_poke8(d, at + 0x01, 0);
        dos_poke16(d, at + 0x02, 512);
        dos_poke8(d, at + 0x04, 63);
        dos_poke8(d, at + 0x05, 6);
        dos_poke16(d, at + 0x06, 1);
        dos_poke8(d, at + 0x08, 2);
        dos_poke16(d, at + 0x09, 512);
        dos_poke16(d, at + 0x0B, 545);
        dos_poke16(d, at + 0x0D, 65535);
        dos_poke16(d, at + 0x0F, 256);
        dos_poke16(d, at + 0x11, 513);
        dos_poke32(d, at + 0x13, far_dos(DG_LOL + 0x22));
        dos_poke8(d, at + 0x17, 0xF8);
        dos_poke8(d, at + 0x18, 0);
        dos_poke32(d, at + 0x19, last ? 0xFFFFFFFFu : far_dos(DG_DPB + (i + 1) * DOS_DPB_SIZE));
        dos_poke16(d, at + 0x1D, 2);
        dos_poke16(d, at + 0x1F, 0xFFFF);
    }
}

void dos_info_init(Dos *d)
{
    CoreDate now;
    put_tables(d);
    put_lol(d);
    put_dpbs(d);
    /* the date from the real-time clock */
    core_date_from_seconds(pc_rtc_seconds(&d->m->rtc), &now);
    now.hour = now.minute = now.second = 0;
    d->days = (uint32_t)((core_date_to_seconds(&now) - SECONDS_1980) / 86400);
}

/* ---- Date and time --------------------------------------------------------- */

void dos_clock(Dos *d, uint32_t *ticks)
{
    uint8_t midnight = dos_peek8(d, BDA_MIDNIGHT);
    if (midnight != 0) {
        d->days += midnight;
        dos_poke8(d, BDA_MIDNIGHT, 0);
    }
    *ticks = dos_peek32(d, BDA_TICKS);
}

static void date_of_days(uint32_t days, CoreDate *out)
{
    core_date_from_seconds((int64_t)days * 86400 + SECONDS_1980, out);
}

static unsigned bcd(unsigned v)
{
    return (v / 10) << 4 | (v % 10);
}

DosStatus dos_int21_get_date(Dos *d, DosFrame *f)
{
    CoreDate t;
    uint32_t ticks;
    dos_clock(d, &ticks);
    date_of_days(d->days, &t);
    dos_set_r16(f, X86_ECX, (unsigned)t.year);
    dos_set_r8(f, X86_DH, t.month);
    dos_set_r8(f, X86_DL, t.day);
    dos_set_r8(f, X86_AL, t.weekday);
    return DOS_DONE;
}

static bool date_valid(unsigned year, unsigned month, unsigned day)
{
    static const uint8_t DAYS[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    if (year < 1980 || year > 2099 || month < 1 || month > 12 || day < 1) {
        return false;
    }
    return day <= DAYS[month - 1] && !(month == 2 && day == 29 && !leap);
}

DosStatus dos_int21_set_date(Dos *d, DosFrame *f)
{
    unsigned year, month, day;
    CoreDate t;
    uint32_t ticks;
    DOS_CO_BEGIN(f, 0);
    year = dos_r16(f, X86_ECX);
    month = dos_r8(f, X86_DH);
    day = dos_r8(f, X86_DL);
    if (!date_valid(year, month, day)) {
        dos_set_r8(f, X86_AL, 0xFF);
        return DOS_DONE;
    }
    memset(&t, 0, sizeof(t));
    t.year = (int)year;
    t.month = month;
    t.day = day;
    dos_clock(d, &ticks);
    d->days = (uint32_t)((core_date_to_seconds(&t) - SECONDS_1980) / 86400);
    f->call_ax = 0x0500;   /* the clock's date too */
    f->call_cx = (uint16_t)(bcd(year / 100) << 8 | bcd(year % 100));
    f->call_dx = (uint16_t)(bcd(month) << 8 | bcd(day));
    DOS_CO_INT(d, f, 0, 0x1A);
    dos_set_r8(f, X86_AL, 0);
    DOS_CO_END;
    return DOS_DONE;
}

DosStatus dos_int21_get_time(Dos *d, DosFrame *f)
{
    uint32_t ticks;
    uint64_t hundredths;
    dos_clock(d, &ticks);
    hundredths = (uint64_t)ticks * 8640000u / TICKS_PER_DAY;
    dos_set_r8(f, X86_CH, (unsigned)(hundredths / 360000u));
    dos_set_r8(f, X86_CL, (unsigned)(hundredths / 6000u % 60u));
    dos_set_r8(f, X86_DH, (unsigned)(hundredths / 100u % 60u));
    dos_set_r8(f, X86_DL, (unsigned)(hundredths % 100u));
    return DOS_DONE;
}

DosStatus dos_int21_set_time(Dos *d, DosFrame *f)
{
    unsigned h, m, s, hs;
    uint64_t ticks;
    DOS_CO_BEGIN(f, 0);
    h = dos_r8(f, X86_CH);
    m = dos_r8(f, X86_CL);
    s = dos_r8(f, X86_DH);
    hs = dos_r8(f, X86_DL);
    if (h > 23 || m > 59 || s > 59 || hs > 99) {
        dos_set_r8(f, X86_AL, 0xFF);
        return DOS_DONE;
    }
    ticks = ((uint64_t)(h * 3600u + m * 60u + s) * 100u + hs) * TICKS_PER_DAY / 8640000u;
    f->call_ax = 0x0100;   /* the BIOS's count */
    f->call_cx = (uint16_t)(ticks >> 16);
    f->call_dx = (uint16_t)ticks;
    DOS_CO_INT(d, f, 0, 0x1A);
    f->call_ax = 0x0300;   /* and the clock */
    f->call_cx = (uint16_t)(bcd(dos_r8(f, X86_CH)) << 8 | bcd(dos_r8(f, X86_CL)));
    f->call_dx = (uint16_t)(bcd(dos_r8(f, X86_DH)) << 8);
    DOS_CO_INT(d, f, 0, 0x1A);
    dos_set_r8(f, X86_AL, 0);
    DOS_CO_END;
    return DOS_DONE;
}

/* ---- Small services ----------------------------------------------------------- */

DosStatus dos_int21_set_dta(Dos *d, DosFrame *f)
{
    d->dta_seg = f->r.ds;
    d->dta_off = (uint16_t)dos_r16(f, X86_EDX);
    return DOS_DONE;
}

DosStatus dos_int21_get_dta(Dos *d, DosFrame *f)
{
    f->r.es = d->dta_seg;
    dos_set_r16(f, X86_EBX, d->dta_off);
    return DOS_DONE;
}

static bool drive_of(Dos *d, unsigned dl, unsigned *drive)
{
    *drive = dl == 0 ? d->drive : dl - 1;
    return dos_drive_valid(d, *drive);
}

DosStatus dos_int21_drive_info(Dos *d, DosFrame *f)
{
    unsigned drive;
    if (!drive_of(d, dos_r8(f, X86_AH) == 0x1B ? 0 : dos_r8(f, X86_DL), &drive)) {
        dos_set_r8(f, X86_AL, 0xFF);
        return DOS_DONE;
    }
    dos_set_r8(f, X86_AL, 64);
    dos_set_r16(f, X86_ECX, 512);
    dos_set_r16(f, X86_EDX, 65535);
    f->r.ds = DOS_SEG;
    dos_set_r16(f, X86_EBX, DG_DPB + drive * DOS_DPB_SIZE + 0x17);   /* the media byte */
    return DOS_DONE;
}

DosStatus dos_int21_dpb(Dos *d, DosFrame *f)
{
    unsigned drive;
    if (!drive_of(d, dos_r8(f, X86_AH) == 0x1F ? 0 : dos_r8(f, X86_DL), &drive)) {
        dos_set_r8(f, X86_AL, 0xFF);
        return DOS_DONE;
    }
    dos_set_r8(f, X86_AL, 0);
    f->r.ds = DOS_SEG;
    dos_set_r16(f, X86_EBX, DG_DPB + drive * DOS_DPB_SIZE);
    return DOS_DONE;
}

DosStatus dos_int21_set_vector(Dos *d, DosFrame *f)
{
    uint32_t at = dos_r8(f, X86_AL) * 4u;
    dos_poke16(d, at, dos_r16(f, X86_EDX));
    dos_poke16(d, at + 2, f->r.ds);
    return DOS_DONE;
}

DosStatus dos_int21_get_vector(Dos *d, DosFrame *f)
{
    uint32_t at = dos_r8(f, X86_AL) * 4u;
    dos_set_r16(f, X86_EBX, dos_peek16(d, at));
    f->r.es = dos_peek16(d, at + 2);
    return DOS_DONE;
}

DosStatus dos_int21_set_verify(Dos *d, DosFrame *f)
{
    d->verify = dos_r8(f, X86_AL) != 0;
    return DOS_DONE;
}

DosStatus dos_int21_get_verify(Dos *d, DosFrame *f)
{
    dos_set_r8(f, X86_AL, d->verify ? 1 : 0);
    return DOS_DONE;
}

#define OEM_ID 0x51   /* ours: we never claim to be another DOS (07 §7) */

DosStatus dos_int21_version(Dos *d, DosFrame *f)
{
    unsigned which = dos_r8(f, X86_AL);
    dos_set_r8(f, X86_AL, d->config.version_major);
    dos_set_r8(f, X86_AH, d->config.version_minor);
    dos_set_r8(f, X86_BH, which == 1 ? 0x00 : OEM_ID);   /* AL=01h: not in ROM, not in HMA */
    dos_set_r8(f, X86_BL, 0);
    dos_set_r16(f, X86_ECX, 0);
    return DOS_DONE;
}

DosStatus dos_int21_break(Dos *d, DosFrame *f)
{
    switch (dos_r8(f, X86_AL)) {
    case 0x00:
        dos_set_r8(f, X86_DL, d->break_on ? 1 : 0);
        break;
    case 0x01:
        d->break_on = (dos_r8(f, X86_DL) & 1) != 0;
        break;
    case 0x02: {
        bool old = d->break_on;
        d->break_on = (dos_r8(f, X86_DL) & 1) != 0;
        dos_set_r8(f, X86_DL, old ? 1 : 0);
        break;
    }
    case 0x05:
        dos_set_r8(f, X86_DL, 3);   /* booted from C: */
        break;
    case 0x06:
        dos_set_r8(f, X86_BL, d->config.version_major);
        dos_set_r8(f, X86_BH, d->config.version_minor);
        dos_set_r16(f, X86_EDX, 0);
        break;
    default:
        dos_set_r8(f, X86_AL, 0xFF);
        break;
    }
    return DOS_DONE;
}

DosStatus dos_int21_indos(Dos *d, DosFrame *f)
{
    CORE_UNUSED(d);
    f->r.es = DOS_SEG;
    dos_set_r16(f, X86_EBX, DG_INDOS);
    return DOS_DONE;
}

DosStatus dos_int21_switch_char(Dos *d, DosFrame *f)
{
    CORE_UNUSED(d);
    switch (dos_r8(f, X86_AL)) {
    case 0x00: dos_set_r8(f, X86_DL, '/'); dos_set_r8(f, X86_AL, 0); break;
    case 0x01: dos_set_r8(f, X86_AL, 0); break;
    default:   dos_set_r8(f, X86_AL, 0xFF); break;
    }
    return DOS_DONE;
}

DosStatus dos_int21_country(Dos *d, DosFrame *f)
{
    if (dos_r16(f, X86_EDX) == 0xFFFF) {
        return dos_r8(f, X86_AL) <= 1 ? dos_ok(f) : dos_error(d, f, DE_FUNCTION);   /* set */
    }
    {
        uint8_t info[sizeof(COUNTRY)];
        dos_read_guest(d, dos_linear(DOS_SEG, DG_COUNTRY), info, sizeof(info));
        dos_write_guest(d, dos_linear(f->r.ds, dos_r16(f, X86_EDX)), info, sizeof(info));
    }
    dos_set_r16(f, X86_EBX, 1);
    dos_set_r16(f, X86_EAX, 1);
    return dos_ok(f);
}

DosStatus dos_int21_lol(Dos *d, DosFrame *f)
{
    CORE_UNUSED(d);
    f->r.es = DOS_SEG;
    dos_set_r16(f, X86_EBX, DG_LOL);
    return DOS_DONE;
}

DosStatus dos_int21_ext_error(Dos *d, DosFrame *f)
{
    dos_set_r16(f, X86_EAX, d->error);
    dos_set_r8(f, X86_BH, d->error_class);
    dos_set_r8(f, X86_BL, d->error_action);
    dos_set_r8(f, X86_CH, d->error_locus);
    return DOS_DONE;
}

DosStatus dos_int21_network(Dos *d, DosFrame *f)
{
    unsigned ax = dos_r16(f, X86_EAX);
    if (ax == 0x5D0A) {
        return dos_ok(f);   /* set extended error: kept as is */
    }
    return dos_error(d, f, ax == 0x5F02 ? DE_NO_MORE_FILES : DE_FUNCTION);
}

DosStatus dos_int21_dbcs(Dos *d, DosFrame *f)
{
    CORE_UNUSED(d);
    if (dos_r8(f, X86_AL) != 0) {
        dos_set_r8(f, X86_AL, 0xFF);
        return DOS_DONE;
    }
    f->r.ds = DOS_SEG;
    dos_set_r16(f, X86_ESI, DG_DBCS);
    dos_set_r8(f, X86_AL, 0);
    return DOS_DONE;
}

DosStatus dos_int21_country_ext(Dos *d, DosFrame *f)
{
    static const uint16_t TABLES[8] = { 0, 0, DG_UPCASE, 0, DG_FUPCASE, DG_TERMINATORS,
                                        DG_COLLATE, DG_DBCS };
    unsigned op = dos_r8(f, X86_AL);
    uint32_t out = dos_linear(f->r.es, dos_r16(f, X86_EDI));
    unsigned size = dos_r16(f, X86_ECX);
    uint8_t info[0x29];
    uint32_t i;
    switch (op) {
    case 0x01:
        info[0] = 1;
        info[1] = 0x26;
        info[2] = 0;
        info[3] = 1;   /* country */
        info[4] = 0;
        info[5] = 437 & 0xFF;
        info[6] = 437 >> 8;
        dos_read_guest(d, dos_linear(DOS_SEG, DG_COUNTRY), info + 7, sizeof(COUNTRY));
        if (size > sizeof(info)) {
            size = sizeof(info);
        }
        if (size < 5) {
            return dos_error(d, f, DE_FUNCTION);
        }
        dos_write_guest(d, out, info, size);
        dos_set_r16(f, X86_ECX, size);
        return dos_ok(f);
    case 0x02: case 0x04: case 0x05: case 0x06: case 0x07:
        dos_poke8(d, out, op);
        dos_poke16(d, out + 1, TABLES[op]);
        dos_poke16(d, out + 3, DOS_SEG);
        dos_set_r16(f, X86_ECX, 5);
        return dos_ok(f);
    case 0x20:
        dos_set_r8(f, X86_DL, upper_of((uint8_t)dos_r8(f, X86_DL)));
        return dos_ok(f);
    case 0x21:
    case 0x22: {
        uint32_t at = dos_linear(f->r.ds, dos_r16(f, X86_EDX));
        for (i = 0; op == 0x21 ? i < size : dos_peek8(d, at + i) != 0; i++) {
            dos_poke8(d, at + i, upper_of(dos_peek8(d, at + i)));
        }
        return dos_ok(f);
    }
    case 0x23: {
        uint8_t c = upper_of((uint8_t)dos_r8(f, X86_DL));
        dos_set_r16(f, X86_EAX, c == 'Y' ? 1 : c == 'N' ? 0 : 2);
        return dos_ok(f);
    }
    default:
        return dos_error(d, f, DE_FUNCTION);
    }
}

DosStatus dos_int21_code_page(Dos *d, DosFrame *f)
{
    switch (dos_r8(f, X86_AL)) {
    case 0x01:
        dos_set_r16(f, X86_EBX, 437);
        dos_set_r16(f, X86_EDX, 437);
        return dos_ok(f);
    case 0x02:
        return dos_ok(f);
    default:
        return dos_error(d, f, DE_FUNCTION);
    }
}

DosStatus dos_int21_lfn(Dos *d, DosFrame *f)
{
    CORE_UNUSED(d);
    dos_set_r16(f, X86_EAX, 0x7100);   /* no long file names */
    dos_set_flag(f, X86_FLAG_CF, true);
    return DOS_DONE;
}

DosStatus dos_int21_disk_reset(Dos *d, DosFrame *f)
{
    CORE_UNUSED(d);
    CORE_UNUSED(f);
    return DOS_DONE;
}

DosStatus dos_int25(Dos *d, DosFrame *f)
{
    CORE_UNUSED(d);
    dos_set_r16(f, X86_EAX, 0x8002);   /* drive not ready */
    dos_set_flag(f, X86_FLAG_CF, true);
    return DOS_DONE;
}
