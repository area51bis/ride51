#include "ui/UIHotkeyLabel.h"

#include "core/str.h"

#include <string.h>

uint32_t UIHotkeyLabel::fold(uint32_t cp)
{
    if ((cp >= 'A' && cp <= 'Z') || (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7)) {
        return cp + 32;
    }
    return cp;
}

UIHotkeyLabel::UIHotkeyLabel(const char *marked) : _hotkeyIndex(-1), _hotkey(0)
{
    set(marked);
}

void UIHotkeyLabel::set(const char *marked)
{
    CoreStrBuf out;
    size_t i = 0, len = marked ? strlen(marked) : 0;
    bool nextIsHotkey = false;
    int chars = 0;

    _hotkeyIndex = -1;
    _hotkey = 0;
    core_strbuf_init(&out);
    while (i < len) {
        uint32_t cp;
        size_t n;
        if (marked[i] == '&') {
            if (i + 1 < len && marked[i + 1] == '&') {
                i++;                      /* "&&": keep one literal '&' */
            } else {
                nextIsHotkey = _hotkeyIndex < 0;
                i++;
                continue;
            }
        }
        n = core_utf8_decode(marked + i, len - i, &cp);
        if (nextIsHotkey) {
            _hotkeyIndex = chars;
            _hotkey = fold(cp);
            nextIsHotkey = false;
        }
        core_strbuf_append(&out, marked + i, n);
        i += n;
        chars++;
    }
    _text.set(core_strbuf_cstr(&out), out.len);
    core_strbuf_fini(&out);
}

void UIHotkeyLabel::appendEscaped(const char *text, CoreStrBuf *out)
{
    for (; *text; text++) {
        core_strbuf_append_str(out, *text == '&' ? CORE_STR_LIT("&&") : core_str_make(text, 1));
    }
}
