#include "ui/UITooltipContent.h"

#include <string.h>

UITooltipContent::UITooltipContent() : emBegin(-1), emEnd(-1)
{
    core_array_init(&_roles, sizeof(UIRole));
}

UITooltipContent::UITooltipContent(const UIString &plain) : text(plain), emBegin(-1), emEnd(-1)
{
    core_array_init(&_roles, sizeof(UIRole));
}

UITooltipContent::UITooltipContent(const UITooltipContent &other)
    : code(other.code), text(other.text), footer(other.footer), emBegin(other.emBegin),
      emEnd(other.emEnd)
{
    core_array_init(&_roles, sizeof(UIRole));
    setRoles(CORE_ARRAY_DATA(&other._roles, UIRole), other._roles.count);
}

UITooltipContent &UITooltipContent::operator=(const UITooltipContent &other)
{
    if (this != &other) {
        code = other.code;
        text = other.text;
        footer = other.footer;
        emBegin = other.emBegin;
        emEnd = other.emEnd;
        setRoles(CORE_ARRAY_DATA(&other._roles, UIRole), other._roles.count);
    }
    return *this;
}

UITooltipContent::~UITooltipContent()
{
    core_array_fini(&_roles);
}

void UITooltipContent::clear()
{
    code.set("");
    text.set("");
    footer.set("");
    emBegin = emEnd = -1;
    core_array_clear(&_roles);
}

bool UITooltipContent::equals(const UITooltipContent &other) const
{
    return code.equals(other.code.cStr()) && text.equals(other.text.cStr()) &&
           footer.equals(other.footer.cStr()) && emBegin == other.emBegin &&
           emEnd == other.emEnd;
}

void UITooltipContent::setRoles(const UIRole *roles, size_t count)
{
    core_array_resize(&_roles, count);
    if (count > 0) {
        memcpy(_roles.data, roles, count * sizeof(UIRole));
    }
}

UITooltipView UITooltipContent::view() const
{
    UITooltipView v;
    v.code = code.cStr();
    v.codeLen = code.length();
    v.roles = _roles.count >= code.length() && code.length() > 0
                  ? CORE_ARRAY_DATA(&_roles, UIRole)
                  : NULL;
    v.emBegin = emBegin;
    v.emEnd = emEnd;
    v.text = text.cStr();
    v.textLen = text.length();
    v.footer = footer.cStr();
    v.footerLen = footer.length();
    return v;
}

UITooltipLines::UITooltipLines(const UITooltipView &view, int chars)
{
    code.wrap(view.code, view.codeLen, chars);
    text.wrap(view.text, view.textLen, chars);
    footer.wrap(view.footer, view.footerLen, chars);
}

int UITooltipLines::widest() const
{
    return CORE_MAX(code.widest(), CORE_MAX(text.widest(), footer.widest()));
}
