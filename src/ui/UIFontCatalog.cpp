#include "ui/UIFontCatalog.h"

#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/fs.h"

#include <stdlib.h>
#include <string.h>

/* ---- A face loaded ----------------------------------------------------------------- */

/* The bytes of a file in memory, read as font_ttf_describe asks. */
struct UIFontBytes {
    const char *data;
    size_t      size;
};

static bool readBytes(void *user, uint64_t offset, void *buffer, size_t size)
{
    const UIFontBytes *b = static_cast<const UIFontBytes *>(user);
    if (offset > b->size || size > b->size - (size_t)offset) {
        return false;
    }
    memcpy(buffer, b->data + offset, size);
    return true;
}

UIFontFace *UIFontFace::load(const char *path, uint32_t index, CoreError *err)
{
    UIFontFace *f = new UIFontFace();
    UIFontBytes bytes = { NULL, 0 };
    if (plat_file_read_all(path, &f->_data, &bytes.size, err) != CORE_STATUS_OK) {
        delete f;
        return NULL;
    }
    bytes.data = f->_data;
    if (!font_ttf_describe(readBytes, &bytes, index, &f->_description) ||
        font_ttf_create(reinterpret_cast<const uint8_t *>(f->_data), bytes.size, index,
                        &f->_ttf, err) != CORE_STATUS_OK) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s is not a TrueType font", path);
        delete f;
        return NULL;
    }
    f->_path.set(path);
    f->_index = index;
    return f;
}

UIFontFace::~UIFontFace()
{
    font_ttf_destroy(_ttf);
    core_free(_data);
}

/* ---- The catalogue ----------------------------------------------------------------- */

/* The face a family uses. */
struct UIFontCatalog::Face {
    char     family[FONT_TTF_FAMILY_MAX];
    char    *path;    /* core_alloc'd */
    uint32_t index;   /* in its file */
    int      score;   /* how far from the regular face: lower is better */
};

/* A directory being listed. */
struct UIFontCatalog::Listing {
    UIFontCatalog *catalog;
    const char    *dir;
    int            depth;
};

enum { MAX_DEPTH = 8 };

UIFontCatalog::UIFontCatalog()
{
    core_array_init(&_faces, sizeof(Face));
}

UIFontCatalog::~UIFontCatalog()
{
    clear();
    core_array_fini(&_faces);
}

void UIFontCatalog::clear()
{
    size_t i;
    for (i = 0; i < _faces.count; i++) {
        core_free(CORE_ARRAY_AT(&_faces, Face, i)->path);
    }
    core_array_clear(&_faces);
    _families.clear();
}

static void addDir(const char *path, void *user)
{
    static_cast<UIStringList *>(user)->add(path);
}

void UIFontCatalog::scan()
{
    UIStringList dirs;
    plat_font_dirs(addDir, &dirs);
    scan(dirs);
}

/* Case-insensitive order of the families' names (ASCII letters folded). */
static int compareFaces(const void *a, const void *b)
{
    const unsigned char *x = reinterpret_cast<const unsigned char *>(
        static_cast<const char *>(a));
    const unsigned char *y = reinterpret_cast<const unsigned char *>(
        static_cast<const char *>(b));
    for (;; x++, y++) {
        int cx = *x >= 'A' && *x <= 'Z' ? *x + 32 : *x;
        int cy = *y >= 'A' && *y <= 'Z' ? *y + 32 : *y;
        if (cx != cy || cx == 0) {
            return cx - cy;
        }
    }
}

void UIFontCatalog::scan(const UIStringList &dirs)
{
    int i;
    clear();
    for (i = 0; i < dirs.count(); i++) {
        scanDir(dirs.at(i).cStr(), 0);
    }
    /* Face starts with its family's name: sorted as names. */
    if (_faces.count > 1) {
        qsort(_faces.data, _faces.count, sizeof(Face), compareFaces);
    }
    for (i = 0; i < (int)_faces.count; i++) {
        _families.add(CORE_ARRAY_AT(&_faces, Face, (size_t)i)->family);
    }
}

void UIFontCatalog::scanDir(const char *dir, int depth)
{
    Listing listing;
    listing.catalog = this;
    listing.dir = dir;
    listing.depth = depth;
    plat_dir_list(dir, onEntry, &listing, NULL);   /* a directory that is not there: none */
}

bool UIFontCatalog::onEntry(const char *name, bool isDir, void *user)
{
    static const char *const EXTENSIONS[] = { "ttf", "ttc", "otf" };
    Listing   *l = static_cast<Listing *>(user);
    CoreStrBuf path;
    size_t     i;
    core_strbuf_init(&path);
    core_strbuf_append_cstr(&path, l->dir);
    core_path_append(&path, core_str_from_cstr(name));
    if (isDir) {
        if (l->depth < MAX_DEPTH) {
            l->catalog->scanDir(core_strbuf_cstr(&path), l->depth + 1);
        }
    } else {
        CoreStr ext = core_path_extension(core_str_from_cstr(name));
        for (i = 0; i < CORE_ARRAY_COUNT(EXTENSIONS); i++) {
            if (core_str_eq_nocase(ext, core_str_from_cstr(EXTENSIONS[i]))) {
                l->catalog->scanFile(core_strbuf_cstr(&path));
                break;
            }
        }
    }
    core_strbuf_fini(&path);
    return true;
}

static bool readFile(void *user, uint64_t offset, void *buffer, size_t size)
{
    PlatFile *file = static_cast<PlatFile *>(user);
    size_t    got = 0;
    return plat_file_seek(file, (int64_t)offset, PLAT_SEEK_SET, NULL, NULL) == CORE_STATUS_OK &&
           plat_file_read(file, buffer, size, &got, NULL) == CORE_STATUS_OK && got == size;
}

/* Each monospaced face of the file: its family's, if it is nearer the
 * regular face than the one kept. */
void UIFontCatalog::scanFile(const char *path)
{
    PlatFile *file = NULL;
    uint32_t  count, k;
    size_t    i;
    if (plat_file_open(path, PLAT_FILE_READ, &file, NULL) != CORE_STATUS_OK) {
        return;
    }
    count = font_ttf_face_count(readFile, file);
    for (k = 0; k < count; k++) {
        FontTtfDescription d;
        Face face;
        if (!font_ttf_describe(readFile, file, k, &d) || !d.monospaced) {
            continue;
        }
        memcpy(face.family, d.family, sizeof face.family);
        face.index = k;
        face.score = (d.weight > 400 ? d.weight - 400 : 400 - d.weight) + (d.italic ? 1000 : 0);
        for (i = 0; i < _faces.count; i++) {
            if (strcmp(CORE_ARRAY_AT(&_faces, Face, i)->family, face.family) == 0) {
                break;
            }
        }
        if (i == _faces.count) {
            face.path = static_cast<char *>(core_alloc(strlen(path) + 1));
            strcpy(face.path, path);
            core_array_append(&_faces, &face);
        } else if (face.score < CORE_ARRAY_AT(&_faces, Face, i)->score) {
            Face *kept = CORE_ARRAY_AT(&_faces, Face, i);
            core_free(kept->path);
            *kept = face;
            kept->path = static_cast<char *>(core_alloc(strlen(path) + 1));
            strcpy(kept->path, path);
        }
    }
    plat_file_close(file);
}

UIFontFace *UIFontCatalog::open(const char *family, CoreError *err) const
{
    int i = _families.find(family);
    if (i < 0) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "the font \"%s\" is not installed", family);
        return NULL;
    }
    return UIFontFace::load(CORE_ARRAY_AT(&_faces, Face, (size_t)i)->path,
                            CORE_ARRAY_AT(&_faces, Face, (size_t)i)->index, err);
}
