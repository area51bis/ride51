/*
 * core/textcodec.c - Text files to and from UTF-8 (see the header).
 */
#include "core/textcodec.h"

#include <string.h>

/* The upper halves (0x80..0xFF) of the 8-bit encodings, as code points. */
static const uint16_t CP437_HIGH[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7,
    0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,
    0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9,
    0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192,
    0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA,
    0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556,
    0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F,
    0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B,
    0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
    0x03B1, 0x00DF, 0x0393, 0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4,
    0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229,
    0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248,
    0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2, 0x25A0, 0x00A0,
};

/* What the PC draws for the control codes 00h-1Fh. */
static const uint16_t CP437_LOW[32] = {
    0x0000, 0x263A, 0x263B, 0x2665, 0x2666, 0x2663, 0x2660, 0x2022,
    0x25D8, 0x25CB, 0x25D9, 0x2642, 0x2640, 0x266A, 0x266B, 0x263C,
    0x25BA, 0x25C4, 0x2195, 0x203C, 0x00B6, 0x00A7, 0x25AC, 0x21A8,
    0x2191, 0x2193, 0x2192, 0x2190, 0x221F, 0x2194, 0x25B2, 0x25BC,
};

uint32_t core_cp437_picture(uint8_t byte)
{
    if (byte < 0x20) {
        return CP437_LOW[byte];
    }
    if (byte == 0x7F) {
        return 0x2302;
    }
    return byte < 0x80 ? byte : CP437_HIGH[byte - 0x80];
}

static const uint16_t CP850_HIGH[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7,
    0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,
    0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9,
    0x00FF, 0x00D6, 0x00DC, 0x00F8, 0x00A3, 0x00D8, 0x00D7, 0x0192,
    0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA,
    0x00BF, 0x00AE, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x00C1, 0x00C2, 0x00C0,
    0x00A9, 0x2563, 0x2551, 0x2557, 0x255D, 0x00A2, 0x00A5, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x00E3, 0x00C3,
    0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x00A4,
    0x00F0, 0x00D0, 0x00CA, 0x00CB, 0x00C8, 0x0131, 0x00CD, 0x00CE,
    0x00CF, 0x2518, 0x250C, 0x2588, 0x2584, 0x00A6, 0x00CC, 0x2580,
    0x00D3, 0x00DF, 0x00D4, 0x00D2, 0x00F5, 0x00D5, 0x00B5, 0x00FE,
    0x00DE, 0x00DA, 0x00DB, 0x00D9, 0x00FD, 0x00DD, 0x00AF, 0x00B4,
    0x00AD, 0x00B1, 0x2017, 0x00BE, 0x00B6, 0x00A7, 0x00F7, 0x00B8,
    0x00B0, 0x00A8, 0x00B7, 0x00B9, 0x00B3, 0x00B2, 0x25A0, 0x00A0,
};

/* Windows-1252 differs from ISO-8859-1 in 0x80..0x9F (its five unassigned
 * bytes keep their C1 code points). */
static const uint16_t CP1252_C1[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

/* ISO-8859-15 differs from ISO-8859-1 in eight bytes. */
static const struct {
    uint8_t  byte;
    uint16_t cp;
} LATIN9_CHANGES[] = {
    { 0xA4, 0x20AC }, { 0xA6, 0x0160 }, { 0xA8, 0x0161 }, { 0xB4, 0x017D },
    { 0xB8, 0x017E }, { 0xBC, 0x0152 }, { 0xBD, 0x0153 }, { 0xBE, 0x0178 },
};

static const char *const ENCODING_NAMES[CORE_TEXT_ENCODING_COUNT] = {
    "UTF-8", "CP437", "CP850", "ISO-8859-1", "ISO-8859-15", "Windows-1252",
};

static const char *const EOL_NAMES[CORE_EOL_COUNT] = { "LF", "CRLF", "CR" };
static const char *const EOL_BYTES[CORE_EOL_COUNT] = { "\n", "\r\n", "\r" };

static const char UTF8_BOM[3] = { '\xEF', '\xBB', '\xBF' };

/* The code point of byte `b` (>= 0x80) in an 8-bit encoding. */
static uint32_t high_byte(CoreTextEncoding encoding, uint8_t b)
{
    size_t i;

    switch (encoding) {
    case CORE_TEXT_CP437:
        return CP437_HIGH[b - 0x80];
    case CORE_TEXT_CP850:
        return CP850_HIGH[b - 0x80];
    case CORE_TEXT_WINDOWS_1252:
        return b < 0xA0 ? CP1252_C1[b - 0x80] : b;
    case CORE_TEXT_ISO_8859_15:
        for (i = 0; i < CORE_ARRAY_COUNT(LATIN9_CHANGES); i++) {
            if (LATIN9_CHANGES[i].byte == b) {
                return LATIN9_CHANGES[i].cp;
            }
        }
        return b;
    default:
        return b;   /* ISO-8859-1 */
    }
}

const char *core_text_encoding_name(CoreTextEncoding encoding)
{
    return (unsigned)encoding < CORE_TEXT_ENCODING_COUNT ? ENCODING_NAMES[encoding] : "?";
}

static bool same_ignoring_case(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = (char)(*a >= 'A' && *a <= 'Z' ? *a + 32 : *a);
        char y = (char)(*b >= 'A' && *b <= 'Z' ? *b + 32 : *b);
        if (x != y) {
            return false;
        }
    }
    return *a == *b;
}

bool core_text_encoding_from_name(const char *name, CoreTextEncoding *out)
{
    int i;
    for (i = 0; i < CORE_TEXT_ENCODING_COUNT; i++) {
        if (name && same_ignoring_case(name, ENCODING_NAMES[i])) {
            *out = (CoreTextEncoding)i;
            return true;
        }
    }
    return false;
}

const char *core_text_eol_name(CoreLineEnding eol)
{
    return (unsigned)eol < CORE_EOL_COUNT ? EOL_NAMES[eol] : "?";
}

/* Appends the decoded text from `data` (no BOM): runs of ASCII and of
 * UTF-8 as they are, line breaks as '\n' counted by kind. */
static void decode_body(const char *data, size_t len, CoreTextEncoding encoding,
                        CoreStrBuf *out, size_t counts[CORE_EOL_COUNT])
{
    size_t i = 0;

    while (i < len) {
        size_t end = i;
        while (end < len && data[end] != '\r' && data[end] != '\n' &&
               (encoding == CORE_TEXT_UTF8 || (uint8_t)data[end] < 0x80)) {
            end++;
        }
        core_strbuf_append(out, data + i, end - i);
        i = end;
        if (i >= len) {
            break;
        }
        if (data[i] == '\n') {
            counts[CORE_EOL_LF]++;
            core_strbuf_append_char(out, '\n');
            i++;
        } else if (data[i] == '\r') {
            bool crlf = i + 1 < len && data[i + 1] == '\n';
            counts[crlf ? CORE_EOL_CRLF : CORE_EOL_CR]++;
            core_strbuf_append_char(out, '\n');
            i += crlf ? 2 : 1;
        } else {
            core_strbuf_append_codepoint(out, high_byte(encoding, (uint8_t)data[i]));
            i++;
        }
    }
}

CoreStatus core_text_decode(const char *data, size_t len, CoreTextEncoding encoding,
                            CoreStrBuf *out, CoreTextFormat *format, CoreError *err)
{
    size_t counts[CORE_EOL_COUNT] = { 0, 0, 0 };
    size_t bad = 0;
    int    kinds = 0, i;

    if (len >= 2 && (((uint8_t)data[0] == 0xFF && (uint8_t)data[1] == 0xFE) ||
                     ((uint8_t)data[0] == 0xFE && (uint8_t)data[1] == 0xFF))) {
        return core_error_set(err, CORE_STATUS_UNSUPPORTED, "UTF-16 text is not supported");
    }
    format->encoding = encoding;
    format->bom = encoding == CORE_TEXT_UTF8 && len >= 3 && memcmp(data, UTF8_BOM, 3) == 0;
    if (format->bom) {
        data += 3;
        len -= 3;
    }
    if (encoding == CORE_TEXT_UTF8 && !core_utf8_validate(data, len, &bad)) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "not UTF-8: byte %lu is 0x%02X",
                              (unsigned long)(bad + (format->bom ? 3u : 0u)),
                              (unsigned)(uint8_t)data[bad]);
    }
    decode_body(data, len, encoding, out, counts);
    format->eol = CORE_EOL_LF;
    for (i = 0; i < CORE_EOL_COUNT; i++) {
        kinds += counts[i] > 0;
        if (counts[i] > counts[format->eol]) {
            format->eol = (CoreLineEnding)i;
        }
    }
    format->mixed_eol = kinds > 1;
    return CORE_STATUS_OK;
}

/* The byte for `cp` in an 8-bit encoding, or -1. */
static int byte_for(CoreTextEncoding encoding, uint32_t cp)
{
    int b;
    for (b = 0x80; b < 0x100; b++) {
        if (high_byte(encoding, (uint8_t)b) == cp) {
            return b;
        }
    }
    return -1;
}

void core_text_encode(CoreStr text, const CoreTextFormat *format, CoreStrBuf *out,
                      size_t *unmappable)
{
    const char *eol = EOL_BYTES[format->eol];
    size_t      eol_len = strlen(eol), i = 0, missing = 0;
    bool        utf8 = format->encoding == CORE_TEXT_UTF8;

    if (utf8 && format->bom) {
        core_strbuf_append(out, UTF8_BOM, 3);
    }
    while (i < text.len) {
        size_t end = i;
        while (end < text.len && text.ptr[end] != '\n' &&
               (utf8 || (uint8_t)text.ptr[end] < 0x80)) {
            end++;
        }
        core_strbuf_append(out, text.ptr + i, end - i);
        i = end;
        if (i >= text.len) {
            break;
        }
        if (text.ptr[i] == '\n') {
            core_strbuf_append(out, eol, eol_len);
            i++;
        } else {
            uint32_t cp;
            int      b;
            i += core_utf8_decode(text.ptr + i, text.len - i, &cp);
            b = byte_for(format->encoding, cp);
            missing += b < 0;
            core_strbuf_append_char(out, b < 0 ? '?' : (char)b);
        }
    }
    if (unmappable) {
        *unmappable = missing;
    }
}
