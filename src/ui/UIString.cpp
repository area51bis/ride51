#include "ui/UIString.h"

#include "core/alloc.h"
#include "core/str.h"

#include <string.h>

UIString::UIString() : _data(NULL), _len(0)
{
}

UIString::UIString(const char *utf8) : _data(NULL), _len(0)
{
    set(utf8);
}

UIString::UIString(const char *utf8, size_t len) : _data(NULL), _len(0)
{
    set(utf8, len);
}

UIString::UIString(const UIString &other) : _data(NULL), _len(0)
{
    set(other.cStr(), other._len);
}

UIString::~UIString()
{
    core_free(_data);
}

UIString &UIString::operator=(const UIString &other)
{
    if (this != &other) {
        set(other.cStr(), other._len);
    }
    return *this;
}

void UIString::set(const char *utf8)
{
    set(utf8, utf8 ? strlen(utf8) : 0);
}

void UIString::set(const char *utf8, size_t len)
{
    /* Copy first: `utf8` may point into our own buffer. */
    char *copy = static_cast<char *>(core_alloc(len + 1));
    if (len) {
        memcpy(copy, utf8, len);
    }
    copy[len] = '\0';
    core_free(_data);
    _data = copy;
    _len = len;
}

size_t UIString::charCount() const
{
    return core_utf8_count(cStr(), _len);
}

bool UIString::equals(const char *utf8) const
{
    return strcmp(cStr(), utf8 ? utf8 : "") == 0;
}
