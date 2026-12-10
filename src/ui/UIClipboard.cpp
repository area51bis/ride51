#include "ui/UIClipboard.h"

#include <string.h>

/* How long a paste waits for the program that owns the clipboard. */
static const uint64_t PASTE_TIMEOUT_NS = 500000000u;

UIClipboard::~UIClipboard()
{
}

void UIClipboard::setLine(const char *utf8, size_t len)
{
    setText(utf8, len);
    _line.set(utf8, len);
}

bool UIClipboard::isLine(const char *utf8, size_t len) const
{
    return len > 0 && _line.length() == len && memcmp(_line.cStr(), utf8, len) == 0;
}

void UIMemoryClipboard::setText(const char *utf8, size_t len)
{
    _text.set(utf8, len);
}

bool UIMemoryClipboard::getText(CoreStrBuf *out)
{
    if (_text.empty()) {
        return false;
    }
    core_strbuf_append(out, _text.cStr(), _text.length());
    return true;
}

void UIPlatClipboard::setText(const char *utf8, size_t len)
{
    plat_clipboard_set_text(_window, utf8, len);
}

bool UIPlatClipboard::getText(CoreStrBuf *out)
{
    return plat_clipboard_get_text(_window, out, PASTE_TIMEOUT_NS, NULL) == CORE_STATUS_OK;
}
