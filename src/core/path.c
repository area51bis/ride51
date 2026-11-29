#include "core/path.h"

#include <string.h>

bool core_path_is_separator(char c)
{
#if defined(CORE_OS_WINDOWS)
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

/* Length of `path` without trailing separators (but never below 1 for "/"). */
static size_t trimmed_length(CoreStr path)
{
    size_t len = path.len;
    while (len > 1 && core_path_is_separator(path.ptr[len - 1])) {
        len--;
    }
    return len;
}

/* Index just after the last separator within the first `len` bytes. */
static size_t last_component_start(CoreStr path, size_t len)
{
    size_t i = len;
    while (i > 0 && !core_path_is_separator(path.ptr[i - 1])) {
        i--;
    }
    return i;
}

bool core_path_is_absolute(CoreStr path)
{
    if (path.len >= 1 && core_path_is_separator(path.ptr[0])) {
        return true;
    }
#if defined(CORE_OS_WINDOWS)
    if (path.len >= 3 && path.ptr[1] == ':' && core_path_is_separator(path.ptr[2])) {
        return true;
    }
#endif
    return false;
}

void core_path_append(CoreStrBuf *out, CoreStr component)
{
    size_t start = 0;

    if (core_path_is_absolute(component)) {
        core_strbuf_clear(out);
    } else {
        while (start < component.len && core_path_is_separator(component.ptr[start])) {
            start++;
        }
        if (out->len > 0 && !core_path_is_separator(out->data[out->len - 1])) {
            core_strbuf_append_char(out, '/');
        }
    }
    core_strbuf_append(out, component.ptr + start, component.len - start);
}

CoreStr core_path_filename(CoreStr path)
{
    size_t len = trimmed_length(path);
    size_t start = last_component_start(path, len);
    if (len == 1 && core_path_is_separator(path.ptr[0])) {
        return core_str_make(path.ptr, 0);   /* root has no filename */
    }
    return core_str_make(path.ptr + start, len - start);
}

CoreStr core_path_parent(CoreStr path)
{
    size_t len = trimmed_length(path);
    size_t start = last_component_start(path, len);
    size_t end = start;

    while (end > 1 && core_path_is_separator(path.ptr[end - 1])) {
        end--;   /* drop the separator(s) before the last component */
    }
    if (end == 1 && start >= 1 && core_path_is_separator(path.ptr[0])) {
        return core_str_make(path.ptr, 1);   /* parent is the root */
    }
    return core_str_make(path.ptr, start == 0 ? 0 : end);
}

CoreStr core_path_extension(CoreStr path)
{
    CoreStr name = core_path_filename(path);
    size_t i = name.len;

    while (i > 1) {
        i--;
        if (name.ptr[i] == '.') {
            return core_str_make(name.ptr + i + 1, name.len - i - 1);
        }
    }
    return core_str_make(name.ptr + name.len, 0);
}

/* Length of the root prefix of `path`: "/" (1), "C:/" on Windows (3), or
 * 0 for a relative path. */
static size_t root_length(CoreStr path)
{
#if defined(CORE_OS_WINDOWS)
    if (path.len >= 3 && path.ptr[1] == ':' && core_path_is_separator(path.ptr[2])) {
        return 3;
    }
#endif
    return path.len >= 1 && core_path_is_separator(path.ptr[0]) ? 1 : 0;
}

void core_path_normalize(CoreStrBuf *path)
{
    CoreStrBuf out;
    CoreStr in = core_strbuf_view(path);
    size_t root = root_length(in), i = root, kept = 0;   /* components that ".." may cancel */

    if (in.len == 0) {
        return;
    }
    core_strbuf_init(&out);
    core_strbuf_append(&out, in.ptr, root);
    if (root > 0) {
        out.data[root - 1] = '/';
    }
    while (i < in.len) {
        size_t start = i, len;
        while (i < in.len && !core_path_is_separator(in.ptr[i])) {
            i++;
        }
        len = i - start;
        while (i < in.len && core_path_is_separator(in.ptr[i])) {
            i++;
        }
        if (len == 0 || (len == 1 && in.ptr[start] == '.')) {
            continue;
        }
        if (len == 2 && in.ptr[start] == '.' && in.ptr[start + 1] == '.') {
            if (kept > 0) {
                /* Drop the last component and its separator. */
                size_t end = out.len;
                while (end > root && out.data[end - 1] != '/') {
                    end--;
                }
                core_strbuf_truncate(&out, end > root ? end - 1 : root);
                kept--;
                continue;
            }
            if (root > 0) {
                continue;   /* nothing above the root */
            }
        } else {
            kept++;
        }
        if (out.len > root) {
            core_strbuf_append_char(&out, '/');
        }
        core_strbuf_append(&out, in.ptr + start, len);
    }
    if (out.len == 0) {
        core_strbuf_append_char(&out, '.');
    }
    core_strbuf_clear(path);
    core_strbuf_append(path, out.data, out.len);
    core_strbuf_fini(&out);
}

void core_path_resolve(CoreStrBuf *out, CoreStr base, CoreStr path)
{
    core_strbuf_clear(out);
    core_strbuf_append(out, base.ptr, base.len);
    core_path_append(out, path);
    core_path_normalize(out);
}

CoreStr core_path_inside(CoreStr path, CoreStr base)
{
    size_t n = trimmed_length(base);
    if (base.len == 0 || path.len <= n || memcmp(path.ptr, base.ptr, n) != 0) {
        return path;
    }
    if (core_path_is_separator(base.ptr[n - 1])) {   /* a root: "/" */
        return core_str_make(path.ptr + n, path.len - n);
    }
    if (!core_path_is_separator(path.ptr[n])) {
        return path;
    }
    return core_str_make(path.ptr + n + 1, path.len - n - 1);
}

static char fold_ascii(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* Bytes of the UTF-8 sequence that starts with `c` (1 for invalid bytes). */
static size_t utf8_step(unsigned char c)
{
    return c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
}

bool core_path_match(CoreStr pattern, CoreStr name, bool fold_case)
{
    size_t p = 0, n = 0;
    size_t star = (size_t)-1, resume = 0;   /* last '*' and where its run ends */

    while (n < name.len) {
        if (p < pattern.len && pattern.ptr[p] == '*') {
            star = ++p;
            resume = n;
        } else if (p < pattern.len && pattern.ptr[p] == '?') {
            p++;
            n += utf8_step((unsigned char)name.ptr[n]);
        } else if (p < pattern.len &&
                   (fold_case ? fold_ascii(pattern.ptr[p]) == fold_ascii(name.ptr[n])
                              : pattern.ptr[p] == name.ptr[n])) {
            p++;
            n++;
        } else if (star != (size_t)-1) {
            /* Let the last '*' take one more character and try again. */
            resume += utf8_step((unsigned char)name.ptr[resume]);
            n = resume;
            p = star;
        } else {
            return false;
        }
    }
    while (p < pattern.len && pattern.ptr[p] == '*') {
        p++;
    }
    return p == pattern.len && n <= name.len;
}
