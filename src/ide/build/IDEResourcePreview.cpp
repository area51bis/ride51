#include "ide/build/IDEResourcePreview.h"

#include "core/alloc.h"
#include "core/png.h"
#include "plat/process.h"

#include <string.h>

IDEResourcePreviewer::~IDEResourcePreviewer() {}

namespace {

struct Captured {
    CoreStrBuf out, err;
};

void collect(PlatProcessStream stream, const char *data, size_t len, void *user)
{
    Captured *c = static_cast<Captured *>(user);
    core_strbuf_append(stream == PLAT_PROCESS_STDOUT ? &c->out : &c->err, data, len);
}

/* `word` with each {NAME} its value in `defines` into `out` (one not there: as it is) */
void expand(const char *word, const UIStringList &defines, UIString *out)
{
    CoreStrBuf  text;
    const char *p = word;
    core_strbuf_init(&text);
    while (*p) {
        const char *end = *p == '{' ? strchr(p, '}') : NULL;
        int         i;
        if (!end) {
            core_strbuf_append_char(&text, *p++);
            continue;
        }
        size_t n = (size_t)(end - p - 1);
        for (i = 0; i < defines.count(); i++) {
            const char *d = defines.at(i).cStr();
            if (strncmp(d, p + 1, n) == 0 && (d[n] == '=' || d[n] == '\0')) {
                core_strbuf_append_cstr(&text, d[n] == '=' ? d + n + 1 : "1");
                break;
            }
        }
        if (i == defines.count()) {
            core_strbuf_append(&text, p, n + 2);
        }
        p = end + 1;
    }
    out->set(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
}

}   // namespace

void ideResourcePreview(const char *program, const char *machine, const UIStringList &defines,
                        const UIStringList &words, UITooltipImage *image, UIStringList *told)
{
    static const char  PREFIX[] = "imgconv: ";
    static const uint64_t PUMP_NS = 50000000u;   /* 50 ms */
    static const unsigned PUMPS = PREVIEW_SECONDS * 20;
    UIStringList       expanded;
    const char       **argv = new const char *[(size_t)words.count() + 4];
    int                n = 0, i;
    Captured           cap;
    CoreError          err;
    image->clear();
    argv[n++] = program;
    argv[n++] = machine;
    argv[n++] = "--preview";
    for (i = 0; i < words.count(); i++) {
        UIString word;
        expand(words.at(i).cStr(), defines, &word);
        expanded.add(word.cStr());
    }
    for (i = 0; i < expanded.count(); i++) {
        argv[n++] = expanded.at(i).cStr();
    }
    argv[n] = NULL;
    core_strbuf_init(&cap.out);
    core_strbuf_init(&cap.err);
    PlatProcessDesc desc;
    memset(&desc, 0, sizeof desc);
    desc.argv = argv;
    core_error_clear(&err);
    PlatProcess *p = plat_process_spawn(&desc, &err);
    if (!p) {
        told->add(err.message);
    } else {
        unsigned waited = 0;
        while (!plat_process_pump(p, PUMP_NS, collect, &cap)) {
            if (++waited == PUMPS) {
                plat_process_kill(p);
            }
        }
        int code = plat_process_exit_code(p);
        plat_process_destroy(p);
        CorePicture pic;
        if (code == 0 && core_png_decode((const uint8_t *)cap.out.data, cap.out.len, &pic,
                                         NULL) == CORE_STATUS_OK) {
            image->set(pic.pixels, pic.width, pic.height, pic.width);
            core_free(pic.pixels);
        }
        for (const char *line = core_strbuf_cstr(&cap.err); *line;) {   /* its lines told */
            const char *next = strchr(line, '\n');
            size_t      len = next ? (size_t)(next - line) : strlen(line);
            UIString    text;
            while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ')) {
                len--;
            }
            if (len >= sizeof PREFIX - 1 && memcmp(line, PREFIX, sizeof PREFIX - 1) == 0) {
                line += sizeof PREFIX - 1, len -= sizeof PREFIX - 1;
            }
            if (len > 0) {
                text.set(line, len);
                told->add(text.cStr());
            }
            line = next ? next + 1 : line + len;
            if (!next) {
                break;
            }
        }
    }
    core_strbuf_fini(&cap.out);
    core_strbuf_fini(&cap.err);
    delete[] argv;
}
