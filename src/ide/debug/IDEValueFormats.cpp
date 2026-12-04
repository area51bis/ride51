#include "ide/debug/IDEValueFormats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The formats' names in the project's state, by IDEValueFormat (DEFAULT: none kept). */
static const char *const FORMAT_NAMES[IDE_FORMAT_COUNT] = {
    "default", "signed", "unsigned", "hex", "binary", "char", "bcd",
};

void IDEValueRef::clear()
{
    expression.set("");
    name.set("");
    value.set("");
    edit.set("");
    settable = formats = inMemory = isAddress = pointer = false;
    memset(&at, 0, sizeof(at));
    memset(&target, 0, sizeof(target));
    view = NULL;
}

const char *IDEValueFormats::name(IDEValueFormat format)
{
    return FORMAT_NAMES[format];
}

bool IDEValueFormats::named(const char *text, IDEValueFormat *out)
{
    for (int i = 0; i < IDE_FORMAT_COUNT; i++) {
        if (strcmp(FORMAT_NAMES[i], text) == 0) {
            *out = (IDEValueFormat)i;
            return true;
        }
    }
    return false;
}

IDEValueFormat IDEValueFormats::of(const char *expression) const
{
    IDEValueFormat format = IDE_FORMAT_DEFAULT;
    int            i = expression[0] != '\0' ? _formatKeys.find(expression) : -1;
    if (i >= 0) {
        named(_formatValues.at(i).cStr(), &format);
    }
    return format;
}

void IDEValueFormats::set(const char *expression, IDEValueFormat format)
{
    int i = _formatKeys.find(expression);
    if (expression[0] == '\0') {
        return;
    }
    if (format == IDE_FORMAT_DEFAULT) {
        if (i >= 0) {
            _formatKeys.removeAt(i);
            _formatValues.removeAt(i);
        }
    } else if (i >= 0) {
        _formatValues.set(i, name(format));
    } else {
        _formatKeys.add(expression);
        _formatValues.add(name(format));
    }
}

IDEValueFormat IDEValueFormats::resolve(const char *expression, IDEValueFormat inherited) const
{
    IDEValueFormat own = of(expression);
    return own != IDE_FORMAT_DEFAULT ? own : inherited;
}

unsigned IDEValueFormats::arrayOf(const char *expression) const
{
    int i = expression[0] != '\0' ? _arrayKeys.find(expression) : -1;
    return i >= 0 ? (unsigned)strtoul(_arrayValues.at(i).cStr(), NULL, 10) : 0;
}

void IDEValueFormats::setArray(const char *expression, unsigned count)
{
    int  i = _arrayKeys.find(expression);
    char text[16];
    if (expression[0] == '\0') {
        return;
    }
    count = count > MAX_ARRAY ? (unsigned)MAX_ARRAY : count;
    snprintf(text, sizeof(text), "%u", count);
    if (count == 0) {
        if (i >= 0) {
            _arrayKeys.removeAt(i);
            _arrayValues.removeAt(i);
        }
    } else if (i >= 0) {
        _arrayValues.set(i, text);
    } else {
        _arrayKeys.add(expression);
        _arrayValues.add(text);
    }
}

void IDEValueFormats::clear()
{
    _formatKeys.clear(), _formatValues.clear();
    _arrayKeys.clear(), _arrayValues.clear();
}

void IDEValueFormats::read(const CoreJsonValue *v)
{
    const CoreJsonValue *formats = v != NULL ? core_json_object_get(v, "formats") : NULL;
    const CoreJsonValue *arrays = v != NULL ? core_json_object_get(v, "arrays") : NULL;
    clear();
    for (size_t i = 0; formats != NULL && formats->type == CORE_JSON_OBJECT &&
                       i < formats->as.object.count;
         i++) {
        const CoreJsonMember &m = formats->as.object.members[i];
        IDEValueFormat        format;
        if (m.value->type == CORE_JSON_STRING && named(m.value->as.string.ptr, &format)) {
            set(m.key.ptr, format);
        }
    }
    for (size_t i = 0; arrays != NULL && arrays->type == CORE_JSON_OBJECT &&
                       i < arrays->as.object.count;
         i++) {
        const CoreJsonMember &m = arrays->as.object.members[i];
        if (m.value->type == CORE_JSON_NUMBER && m.value->as.number.is_integer &&
            m.value->as.number.integer > 0) {
            setArray(m.key.ptr, (unsigned)CORE_MIN(m.value->as.number.integer,
                                                   (int64_t)MAX_ARRAY));
        }
    }
}

void IDEValueFormats::write(CoreJsonWriter *w) const
{
    core_json_write_begin_object(w);
    core_json_write_key(w, CORE_STR_LIT("formats"));
    core_json_write_begin_object(w);
    for (int i = 0; i < _formatKeys.count(); i++) {
        core_json_write_key(w, core_str_from_cstr(_formatKeys.at(i).cStr()));
        core_json_write_string(w, core_str_from_cstr(_formatValues.at(i).cStr()));
    }
    core_json_write_end_object(w);
    core_json_write_key(w, CORE_STR_LIT("arrays"));
    core_json_write_begin_object(w);
    for (int i = 0; i < _arrayKeys.count(); i++) {
        core_json_write_key(w, core_str_from_cstr(_arrayKeys.at(i).cStr()));
        core_json_write_integer(w, (int64_t)strtoul(_arrayValues.at(i).cStr(), NULL, 10));
    }
    core_json_write_end_object(w);
    core_json_write_end_object(w);
}
