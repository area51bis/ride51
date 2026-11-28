/*
 * Windows clipboard: CF_UNICODETEXT. Lines end in CR LF there (what other
 * Windows programs paste) and in LF here. The clipboard is the system's:
 * the text stays after our window goes.
 */
#include "plat/display.h"

#include "core/alloc.h"
#include "plat/time.h"
#include "plat/win/win_internal_display.h"

#include <string.h>

/* OpenClipboard fails while another program has it open: tries again until
 * `timeout_ns` passes. */
static bool open_clipboard(PlatWindow *window, uint64_t timeout_ns)
{
    uint64_t deadline = plat_time_ns() + timeout_ns;
    HWND owner = window ? window->hwnd : NULL;
    while (!OpenClipboard(owner)) {
        if (plat_time_ns() >= deadline) {
            return false;
        }
        Sleep(5);
    }
    return true;
}

void plat_clipboard_set_text(PlatWindow *window, const char *utf8, size_t len)
{
    CoreStrBuf text;
    wchar_t *wide;
    size_t i, units;
    HGLOBAL memory;

    core_strbuf_init(&text);
    for (i = 0; i < len; i++) {
        if (utf8[i] == '\n' && (i == 0 || utf8[i - 1] != '\r')) {
            core_strbuf_append_char(&text, '\r');
        }
        core_strbuf_append_char(&text, utf8[i]);
    }
    wide = win_wide(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    units = wcslen(wide) + 1;
    memory = GlobalAlloc(GMEM_MOVEABLE, units * sizeof(wchar_t));
    if (memory != NULL) {
        memcpy(GlobalLock(memory), wide, units * sizeof(wchar_t));
        GlobalUnlock(memory);
        if (open_clipboard(window, 500000000u)) {
            EmptyClipboard();
            if (SetClipboardData(CF_UNICODETEXT, memory) != NULL) {
                memory = NULL;   /* the system's now */
            }
            CloseClipboard();
        }
        if (memory != NULL) {
            GlobalFree(memory);
        }
    }
    core_free(wide);
}

CoreStatus plat_clipboard_get_text(PlatWindow *window, CoreStrBuf *out, uint64_t timeout_ns,
                                   CoreError *err)
{
    HANDLE data;
    const wchar_t *wide;
    CoreStrBuf text;
    size_t i;

    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        return core_error_set(err, CORE_STATUS_NOT_FOUND, "the clipboard holds no text");
    }
    if (!open_clipboard(window, timeout_ns)) {
        return core_error_set(err, CORE_STATUS_TIMEOUT, "another program keeps the clipboard");
    }
    data = GetClipboardData(CF_UNICODETEXT);
    wide = data ? (const wchar_t *)GlobalLock(data) : NULL;
    if (wide == NULL) {
        CloseClipboard();
        return core_error_set(err, CORE_STATUS_NOT_FOUND, "the clipboard holds no text");
    }
    core_strbuf_init(&text);
    win_append_utf8(&text, wide);
    GlobalUnlock(data);
    CloseClipboard();
    for (i = 0; i < text.len; i++) {
        if (!(text.data[i] == '\r' && i + 1 < text.len && text.data[i + 1] == '\n')) {
            core_strbuf_append_char(out, text.data[i]);
        }
    }
    core_strbuf_fini(&text);
    return CORE_STATUS_OK;
}
