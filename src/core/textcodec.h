/*
 * core/textcodec.h - Text files to and from the editor's text (04 §1,
 * A-11): the bytes of a file in one of the supported encodings become
 * UTF-8 with '\n' line breaks, and back.
 *
 * Encodings (A-11): UTF-8 (with or without a byte order mark), CP437 and
 * CP850 (DOS), ISO-8859-1, ISO-8859-15 and Windows-1252. The encoding of a
 * file is always explicit: decoding as UTF-8 fails on bytes that are not
 * UTF-8 (the caller asks which encoding the file uses; a file is never
 * converted silently), and a UTF-16 byte order mark fails as unsupported.
 * The 8-bit encodings decode every byte (Windows-1252's five unassigned
 * bytes to the C1 code points, so they come back unchanged); bytes below
 * 0x80 are ASCII in all of them (CP437's pictures for control codes are a
 * screen matter, not a text one).
 *
 * Line endings: decoding finds LF, CR LF and CR, reports the most common
 * one (LF when there is none) and whether they were mixed; encoding writes
 * the one the format says for every break.
 *
 * Ownership: outputs are appended to the caller's buffers.
 * Thread-safety: pure functions.
 */
#ifndef CORE_TEXTCODEC_H
#define CORE_TEXTCODEC_H

#include "core/status.h"
#include "core/str.h"

CORE_EXTERN_C_BEGIN

typedef enum CoreTextEncoding {
    CORE_TEXT_UTF8,
    CORE_TEXT_CP437,
    CORE_TEXT_CP850,
    CORE_TEXT_ISO_8859_1,
    CORE_TEXT_ISO_8859_15,
    CORE_TEXT_WINDOWS_1252,
    CORE_TEXT_ENCODING_COUNT
} CoreTextEncoding;

typedef enum CoreLineEnding {
    CORE_EOL_LF,
    CORE_EOL_CRLF,
    CORE_EOL_CR,
    CORE_EOL_COUNT
} CoreLineEnding;

typedef struct CoreTextFormat {
    CoreTextEncoding encoding;
    bool             bom;         /* UTF-8 with a byte order mark */
    CoreLineEnding   eol;
    bool             mixed_eol;   /* set by decoding: more than one kind found */
} CoreTextFormat;

/* "UTF-8", "CP437", "CP850", "ISO-8859-1", "ISO-8859-15", "Windows-1252". */
const char *core_text_encoding_name(CoreTextEncoding encoding);
/* By name, ignoring case; false if unknown. */
bool        core_text_encoding_from_name(const char *name, CoreTextEncoding *out);
/* "LF", "CRLF", "CR". */
const char *core_text_eol_name(CoreLineEnding eol);

/* The character code page 437 shows on screen for `byte`: the pictures of
 * the control codes too (01h is U+263A, 7Fh is U+2302), as a PC's video
 * card draws them. 00h is U+0000 (blank). */
uint32_t core_cp437_picture(uint8_t byte);

/* Appends `data` decoded as `encoding` to `out` (UTF-8, '\n' breaks) and
 * fills `format`. Fails with PARSE_ERROR (the offset of the first bad byte
 * in the message) for bytes that are not UTF-8, UNSUPPORTED for a UTF-16
 * byte order mark; `out` is unchanged then. */
CoreStatus core_text_decode(const char *data, size_t len, CoreTextEncoding encoding,
                            CoreStrBuf *out, CoreTextFormat *format, CoreError *err);

/* Appends `text` (UTF-8, '\n' breaks) encoded as `format` says to `out`.
 * Characters the encoding lacks become '?' and are counted in
 * `*unmappable` (may be NULL), so the caller can warn before saving. */
void core_text_encode(CoreStr text, const CoreTextFormat *format, CoreStrBuf *out,
                      size_t *unmappable);

CORE_EXTERN_C_END

#endif /* CORE_TEXTCODEC_H */
