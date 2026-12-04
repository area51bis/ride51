#include "ui/UIRichText.h"

#include <string.h>

UIRichText::UIRichText() : _pinned(0)
{
    core_strbuf_init(&_text);
    core_array_init(&_spans, sizeof(Span));
    core_array_init(&_blocks, sizeof(Block));
}

UIRichText::~UIRichText()
{
    core_strbuf_fini(&_text);
    core_array_fini(&_spans);
    core_array_fini(&_blocks);
}

void UIRichText::clear()
{
    core_strbuf_clear(&_text);
    core_array_clear(&_spans);
    core_array_clear(&_blocks);
    _pinned = 0;
}

void UIRichText::start(int indent, bool code, bool bullet)
{
    Block b;
    b.firstSpan = (int)_spans.count;
    b.spanCount = 0;
    b.indent = indent;
    b.code = code;
    b.bullet = bullet;
    core_array_append(&_blocks, &b);
}

void UIRichText::paragraph(int indent)
{
    start(indent, false, false);
}

void UIRichText::code(int indent)
{
    start(indent, true, false);
}

void UIRichText::item(int indent)
{
    start(indent, false, true);
}

void UIRichText::add(const char *text, size_t len, UIRole role, int target)
{
    Span s;
    if (_blocks.count == 0) {
        paragraph();
    }
    if (len == 0) {
        return;
    }
    s.begin = _text.len;
    core_strbuf_append(&_text, text, len);
    s.end = _text.len;
    s.role = role;
    s.target = target;
    core_array_append(&_spans, &s);
    CORE_ARRAY_AT(&_blocks, Block, _blocks.count - 1)->spanCount++;
}

void UIRichText::add(const char *text, UIRole role, int target)
{
    add(text, strlen(text), role, target);
}

/* One piece per run of bytes in the same role. */
void UIRichText::addRoles(const char *text, size_t len, const UIRole *roles)
{
    size_t a = 0, b;
    while (a < len) {
        for (b = a + 1; b < len && roles[b] == roles[a]; b++) {
        }
        add(text + a, b - a, roles[a]);
        a = b;
    }
}
