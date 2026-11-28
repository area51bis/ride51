/*
 * ide/editor/IDETextFile.h - Text files as the editor holds them (04 §1,
 * A-11): read whole into UTF-8 with '\n' breaks, written back in their own
 * encoding and line endings (core/textcodec), replacing the file at once
 * (plat_file_write_atomic).
 *
 * Reading as UTF-8 fails with PARSE_ERROR when the file is not UTF-8; the
 * caller then asks the user which encoding it uses (a file is never
 * converted silently).
 *
 * Thread-safety: none needed (no state).
 */
#ifndef IDE_EDITOR_TEXT_FILE_H
#define IDE_EDITOR_TEXT_FILE_H

#include "core/textcodec.h"

class IDETextFile {
public:
    /* Appends the text of `path` decoded as `encoding` to `text` and fills
     * `format`. */
    static CoreStatus read(const char *path, CoreTextEncoding encoding, CoreStrBuf *text,
                           CoreTextFormat *format, CoreError *err);
    /* How many characters of `text` `encoding` cannot hold (0 for UTF-8). */
    static size_t     unmappable(CoreStr text, CoreTextEncoding encoding);
    /* Writes `text` to `path` in `format`. */
    static CoreStatus write(const char *path, CoreStr text, const CoreTextFormat &format,
                            CoreError *err);
};

#endif /* IDE_EDITOR_TEXT_FILE_H */
