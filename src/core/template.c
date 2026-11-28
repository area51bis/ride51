#include "core/template.h"

#include <string.h>

CoreStatus core_template_expand(CoreStr text, CoreTemplateLookupFn lookup, void *user,
                                CoreStrBuf *out, CoreError *err)
{
    size_t i = 0;

    while (i < text.len) {
        const char *dollar = (const char *)memchr(text.ptr + i, '$', text.len - i);
        size_t      at = dollar ? (size_t)(dollar - text.ptr) : text.len;
        const char *close;
        CoreStr     name;

        core_strbuf_append(out, text.ptr + i, at - i);
        i = at;
        if (i == text.len) {
            break;
        }
        if (i + 1 < text.len && text.ptr[i + 1] == '$') {
            core_strbuf_append_char(out, '$');
            i += 2;
            continue;
        }
        if (i + 1 >= text.len || text.ptr[i + 1] != '{') {
            core_strbuf_append_char(out, '$');
            i++;
            continue;
        }
        close = (const char *)memchr(text.ptr + i + 2, '}', text.len - i - 2);
        if (!close) {
            return core_error_set(err, CORE_STATUS_PARSE_ERROR, "'${' without '}' in \"%.*s\"",
                                  (int)text.len, text.ptr);
        }
        name = core_str_make(text.ptr + i + 2, (size_t)(close - text.ptr) - i - 2);
        if (!lookup(name, out, user)) {
            return core_error_set(err, CORE_STATUS_NOT_FOUND, "unknown variable ${%.*s}",
                                  (int)name.len, name.ptr);
        }
        i = (size_t)(close - text.ptr) + 1;
    }
    return CORE_STATUS_OK;
}
