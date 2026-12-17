#include "ide/lang/IDEDocImage.h"

#include "core/alloc.h"
#include "core/path.h"
#include "core/png.h"
#include "plat/fs.h"

#include <stdlib.h>
#include <string.h>

static const CoreStr IMAGE = CORE_STR_LIT("\\image");

/* An image's line in a text: bytes [begin, end) (its '\n' not in it), its path and its part
 * ("x,y,w,h"; empty: the whole image). */
struct ImageLine {
    size_t  begin, end;
    CoreStr path, part;
};

static bool isBlank(char c)
{
    return c == ' ' || c == '\t';
}

/* The next word of [*p, end): a quoted one without its quotes (*quoted); *p after it. */
static CoreStr word(const char **p, const char *end, bool *quoted)
{
    const char *s = *p, *e;
    while (s < end && isBlank(*s)) {
        s++;
    }
    *quoted = s < end && *s == '"';
    if (*quoted) {
        s++;
        for (e = s; e < end && *e != '"'; e++) {
        }
        *p = e < end ? e + 1 : e;
        return core_str_make(s, (size_t)(e - s));
    }
    for (e = s; e < end && !isBlank(*e); e++) {
    }
    *p = e;
    return core_str_make(s, (size_t)(e - s));
}

/* "x,y,w,h" into r (when given); false: not such a part. */
static bool readPart(CoreStr part, int *r)
{
    char        text[64];
    const char *p = text;
    int         v[4];
    if (part.len == 0 || part.len >= sizeof text) {
        return false;
    }
    memcpy(text, part.ptr, part.len);
    text[part.len] = 0;
    for (int i = 0; i < 4; i++) {
        char *end;
        long  n = strtol(p, &end, 10);
        if (end == p || *p == '-' || *p == '+' || n > CORE_PNG_MAX_SIDE ||
            *end != (i < 3 ? ',' : 0)) {
            return false;
        }
        v[i] = (int)n;
        p = end + 1;
    }
    if (r != NULL) {
        memcpy(r, v, sizeof v);
    }
    return v[2] > 0 && v[3] > 0;
}

/* The first `\image` line of `s` from byte `from`; false: none. */
static bool findImage(CoreStr s, size_t from, ImageLine *m)
{
    for (size_t at = from; at < s.len;) {
        const char *line = s.ptr + at;
        const char *end = (const char *)memchr(line, '\n', s.len - at);
        size_t      len = end ? (size_t)(end - line) : s.len - at;
        if (len >= IMAGE.len && memcmp(line, IMAGE.ptr, IMAGE.len) == 0 &&
            (len == IMAGE.len || isBlank(line[IMAGE.len]))) {
            const char *p = line + IMAGE.len, *stop = line + len;
            bool        quoted, partQuoted;
            m->begin = at;
            m->end = at + len;
            m->path = word(&p, stop, &quoted);
            m->part = word(&p, stop, &partQuoted);
            if (m->part.len == 0 && !quoted && readPart(m->path, NULL)) {
                m->part = m->path;   /* `\image x,y,w,h`: the input's part */
                m->path = core_str_make(m->path.ptr, 0);
            }
            return true;
        }
        at += len + 1;
    }
    return false;
}

static bool isFile(const char *path)
{
    PlatFileInfo info;
    return plat_file_info(path, &info, NULL) == CORE_STATUS_OK && !info.is_dir;
}

/* Where `path` is: as it is when absolute, else in the first of `dirs` that has it (the first
 * when none has it); `self` when it is empty. */
static void whole(CoreStr path, const char *self, const char *const *dirs, int count,
                  CoreStrBuf *out)
{
    core_strbuf_clear(out);
    if (path.len == 0) {
        core_strbuf_append_cstr(out, self ? self : "");
        return;
    }
    for (int i = 0; i < count; i++) {
        core_path_resolve(out, core_str_from_cstr(dirs[i]), path);
        if (isFile(core_strbuf_cstr(out))) {
            return;
        }
    }
    if (count > 0) {
        core_path_resolve(out, core_str_from_cstr(dirs[0]), path);
    } else {
        core_strbuf_append_str(out, path);
    }
}

void ideDocResolveImages(CoreStr doc, const char *self, const char *const *dirs, int count,
                         CoreStrBuf *out)
{
    CoreStrBuf path;
    ImageLine  m;
    size_t     at = 0;
    core_strbuf_init(&path);
    while (findImage(doc, at, &m)) {
        whole(m.path, self, dirs, count, &path);
        core_strbuf_append_str(out, core_str_make(doc.ptr + at, m.begin - at));
        core_strbuf_append_str(out, IMAGE);
        core_strbuf_append_cstr(out, " \"");
        core_strbuf_append_cstr(out, core_strbuf_cstr(&path));
        core_strbuf_append_char(out, '"');
        if (m.part.len > 0) {
            core_strbuf_append_char(out, ' ');
            core_strbuf_append_str(out, m.part);
        }
        at = m.end;
    }
    core_strbuf_append_str(out, core_str_make(doc.ptr + at, doc.len - at));
    core_strbuf_fini(&path);
}

/* The picture at `path` (its part) into `image`. */
static void loadImage(CoreStr path, CoreStr part, UITooltipImage *image);

void ideLoadImage(const char *path, UITooltipImage *image)
{
    loadImage(core_str_from_cstr(path), CORE_STR_LIT(""), image);
}

static void loadImage(CoreStr path, CoreStr part, UITooltipImage *image)
{
    CoreStrBuf  file;
    CorePicture pic;
    char       *data = NULL;
    size_t      size = 0;
    int         r[4];
    image->clear();
    core_strbuf_init(&file);
    core_strbuf_append_str(&file, path);
    if (path.len > 0 &&
        plat_file_read_all(core_strbuf_cstr(&file), &data, &size, NULL) == CORE_STATUS_OK &&
        core_png_decode((const uint8_t *)data, size, &pic, NULL) == CORE_STATUS_OK) {
        int x = 0, y = 0, w = pic.width, h = pic.height;
        if (readPart(part, r) && r[0] < w && r[1] < h) {
            x = r[0], y = r[1];
            w = CORE_MIN(r[2], w - x), h = CORE_MIN(r[3], h - y);
        }
        image->set(pic.pixels + (size_t)y * (size_t)pic.width + (size_t)x, w, h, pic.width);
        core_free(pic.pixels);
    }
    core_free(data);
    core_strbuf_fini(&file);
}

void ideDocSplitImage(const char *doc, CoreStrBuf *text, UITooltipImage *image)
{
    CoreStr   s = core_str_from_cstr(doc ? doc : "");
    ImageLine m;
    image->clear();
    if (!findImage(s, 0, &m)) {
        core_strbuf_append_str(text, s);
        return;
    }
    loadImage(m.path, m.part, image);
    size_t begin = m.begin, end = m.end;
    if (end < s.len) {
        end++;   /* its '\n' */
    } else if (begin > 0) {
        begin--;   /* the last line: the '\n' before it */
    }
    core_strbuf_append_str(text, core_str_make(s.ptr, begin));
    core_strbuf_append_str(text, core_str_make(s.ptr + end, s.len - end));
}
