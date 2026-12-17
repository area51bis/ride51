#include "ide/build/IDEProjectResources.h"

#include "core/path.h"
#include "ide/build/IDEResources.h"
#include "ide/build/IDEToolchains.h"
#include "ide/config/IDESettings.h"
#include "ide/workspace/IDEProject.h"

#include <ctype.h>
#include <string.h>

const char IDEProjectResources::MODULE[] = "res.z51";

static const char Z51[] = "z51";

/* The kinds, by IDEResourceKind: their prefixes in the program, ids in the project, names,
 * and their own properties' prefix (NULL: resource.* alone, every kind's). */
static const struct {
    const char *prefix;
    const char *id;
    const char *label;
    const char *keys;
} KINDS[IDE_RESOURCE_KIND_COUNT] = {
    { "IMG_", "image", "Images", "image." },
    { "PAL_", "palette", "Palettes", NULL },
    { "BIN_", "binary", "Binary files", NULL },
};

static const char COMMON_KEYS[] = "resource.";

/* The kinds' files by their names; the last, any other: a file's bytes. */
static const struct {
    const char     *pattern;
    IDEResourceKind kind;
} EXTENSIONS[] = {
    { "*.png", IDE_RESOURCE_IMAGE },
    { "*.gpl", IDE_RESOURCE_PALETTE },
    { "*.pal", IDE_RESOURCE_PALETTE },
};

/* An action's value of the Action property. */
static const struct {
    const char       *value;
    IDEResourceAction action;
} ACTIONS[] = {
    { "convert", IDE_RESOURCE_CONVERT },
    { "copy", IDE_RESOURCE_COPY },
    { "none", IDE_RESOURCE_NONE },
};

IDEProjectResources::IDEProjectResources() : _module(false), _sprites(false), _palette(false)
{
    core_array_init(&_resources, sizeof(IDEResource *));
}

IDEProjectResources::~IDEProjectResources()
{
    clear();
    core_array_fini(&_resources);
}

void IDEProjectResources::clear()
{
    size_t i;
    for (i = 0; i < _resources.count; i++) {
        delete *CORE_ARRAY_AT(&_resources, IDEResource *, i);
    }
    core_array_clear(&_resources);
    _problems.clear();
    _module = _sprites = _palette = false;
    _set.set("");
}

int IDEProjectResources::count() const
{
    return (int)_resources.count;
}

const IDEResource &IDEProjectResources::at(int index) const
{
    return **CORE_ARRAY_AT(&_resources, IDEResource *, index);
}

IDEResourceKind IDEProjectResources::kindOf(const char *path)
{
    CoreStr name = core_path_filename(core_str_from_cstr(path));
    size_t  i;
    for (i = 0; i < CORE_ARRAY_COUNT(EXTENSIONS); i++) {
        if (core_path_match(core_str_from_cstr(EXTENSIONS[i].pattern), name, true)) {
            return EXTENSIONS[i].kind;
        }
    }
    return IDE_RESOURCE_BINARY;
}

const char *IDEProjectResources::prefix(IDEResourceKind kind)
{
    return KINDS[kind].prefix;
}

const char *IDEProjectResources::kindId(IDEResourceKind kind)
{
    return KINDS[kind].id;
}

const char *IDEProjectResources::kindLabel(IDEResourceKind kind)
{
    return KINDS[kind].label;
}

int IDEProjectResources::kindOfId(const char *id)
{
    int k;
    for (k = 0; k < IDE_RESOURCE_KIND_COUNT; k++) {
        if (strcmp(KINDS[k].id, id) == 0) {
            return k;
        }
    }
    return -1;
}

bool IDEProjectResources::kindHas(IDEResourceKind kind, const char *key)
{
    return strncmp(key, COMMON_KEYS, sizeof COMMON_KEYS - 1) == 0 ||
           (KINDS[kind].keys && strncmp(key, KINDS[kind].keys, strlen(KINDS[kind].keys)) == 0);
}

void IDEProjectResources::projectName(const char *dir, const char *path, UIString *out)
{
    CoreStr in = core_path_inside(core_str_from_cstr(path), core_str_from_cstr(dir));
    out->set(in.ptr, in.len);
}

/* The kind's prefix and `path` (below its resources' folder) without its extension, in
 * capitals, each other character '_' ("enemy1/icon.png": ENEMY1_ICON). */
static void defaultName(IDEResourceKind kind, const char *path, UIString *out)
{
    CoreStr    file = core_str_from_cstr(path);
    CoreStr    ext = core_path_extension(core_path_filename(file));
    size_t     n = file.len - (ext.len > 0 ? ext.len + 1 : 0), i;
    CoreStrBuf name;
    core_strbuf_init(&name);
    core_strbuf_append_cstr(&name, IDEProjectResources::prefix(kind));
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)file.ptr[i];
        core_strbuf_append_char(&name, c < 0x80 && isalnum(c) ? (char)toupper(c) : '_');
    }
    out->set(core_strbuf_cstr(&name));
    core_strbuf_fini(&name);
}

/* Its Name property, else its kind's prefix and `below`, its path under its folder. */
static void nameFrom(const IDEResolvedConfig &props, const char *below, UIString *out)
{
    out->set(props.string("resource.name"));
    if (out->empty()) {
        defaultName(IDEProjectResources::kindOf(below), below, out);
    }
}

void IDEProjectResources::nameOf(const IDEProject &project, int target, const char *file,
                                 const char *below, UIString *out)
{
    IDEResolvedConfig props;
    project.resolveResource(kindOf(file), file, target, &props);
    nameFrom(props, below, out);
}

void IDEProjectResources::variants(const IDEProject &project, int target, UIStringList *out)
{
    const char *platform = IDEToolchains::platformShortName(project.targetPlatform(target));
    out->clear();
    out->add(platform);
    if (strcmp(platform, project.name(IDE_LIST_TARGET, target)) != 0) {
        out->add(project.name(IDE_LIST_TARGET, target));
    }
}

/* The action the property `value` names; by default converted by Z51, copied on MS-DOS. */
static IDEResourceAction actionOf(const char *value, const char *toolchain,
                                  const char *platform)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(ACTIONS); i++) {
        if (strcmp(ACTIONS[i].value, value) == 0) {
            return ACTIONS[i].action;
        }
    }
    return strcmp(toolchain, Z51) == 0       ? IDE_RESOURCE_CONVERT
           : strcmp(platform, "msdos") == 0 ? IDE_RESOURCE_COPY
                                            : IDE_RESOURCE_NONE;
}

/* The set's properties (D-144), the Images kind's. */
static const struct {
    const char *key;
    const char *option;   /* "%d": the number, when not its default */
} SET_OPTIONS[] = {
    { "image.first", " --first %d" },
};

bool IDEProjectResources::isSetKey(const char *key)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(SET_OPTIONS); i++) {
        if (strcmp(SET_OPTIONS[i].key, key) == 0) {
            return true;
        }
    }
    return false;
}

void IDEProjectResources::find(const IDEProject &project, int target, const char *toolchain)
{
    IDEResources      files;
    IDEResolvedConfig props;
    UIStringList      suffixes;
    UIString          why;
    CoreStrBuf        name;
    const char       *platform = project.targetPlatform(target);
    const char       *dir = project.dir().cStr();
    int               i, k;

    clear();
    _module = strcmp(toolchain, Z51) == 0;
    project.resolveResource(IDE_RESOURCE_IMAGE, NULL, target, &props);   /* the set's */
    core_strbuf_init(&name);
    for (k = 0; k < (int)CORE_ARRAY_COUNT(SET_OPTIONS); k++) {
        if (props.origin(SET_OPTIONS[k].key) != 0) {
            core_strbuf_append_fmt(&name, SET_OPTIONS[k].option,
                                   props.number(SET_OPTIONS[k].key));
        }
    }
    _set.set(core_strbuf_cstr(&name));
    variants(project, target, &suffixes);
    if (!files.expand(dir, project.resources(), &why, &suffixes)) {
        _problems.add(why.cStr());
    }
    for (i = 0; i < files.count(); i++) {
        IDEResource *r = new IDEResource;
        const char  *below = files.from(i).cStr() + files.walkedRoot(i).length() + 1;
        projectName(dir, files.from(i).cStr(), &r->file);
        r->from = files.from(i);
        r->to = files.to(i);
        r->kind = kindOf(r->file.cStr());
        project.resolveResource(r->kind, r->file.cStr(), target, &props);
        nameFrom(props, below, &r->name);
        r->action = actionOf(props.string("resource.action"), toolchain, platform);
        core_array_append(&_resources, &r);
        if (r->action == IDE_RESOURCE_CONVERT) {
            convert(r, platform, project.dir().cStr(), props);
        }
        for (k = 0; k < i && r->action == IDE_RESOURCE_CONVERT; k++) {
            const IDEResource &other = at(k);
            if (other.action == IDE_RESOURCE_CONVERT &&
                strcmp(other.name.cStr(), r->name.cStr()) == 0) {
                CoreStrBuf text;
                core_strbuf_init(&text);
                core_strbuf_append_fmt(&text, "resources: %s and %s are both %s",
                                       other.file.cStr(), r->file.cStr(), r->name.cStr());
                _problems.add(core_strbuf_cstr(&text));
                core_strbuf_fini(&text);
            }
        }
    }
    core_strbuf_fini(&name);
}

/* imgconv's options a property gives: of a choice's value (NULL: any other than its
 * default), of a flag that is set, or of a number other than its default; only with an image
 * of the type `with` (NULL: any). */
static const struct {
    const char *key;
    const char *value;
    const char *option;   /* "%d": the number; "%s": the text */
    const char *with;
} OPTIONS[] = {
    { "image.piece", "16", " --piece 16", NULL },
    { "image.cell", NULL, " --cell %s", NULL },
    { "image.palette", NULL, " --palette", NULL },
    { "image.type", "tiles", " --tiles", NULL },
    { "image.type", "background", " --background", NULL },
    { "image.bpp", NULL, " --bpp %s", "tiles" },
    { "image.bpp", NULL, " --bpp %s", "background" },
    { "image.cellPalette", NULL, " --cell-palette %d", "background" },
};

/* imgconv's --screen-mode of a bitmap's graphic (image.type), each machine's mode */
static const struct {
    const char *platform;
    const char *type;
    int mode;
} BITMAP_MODES[] = {
    { "c64", "bitmap", 3 },
    { "c64", "multicolor", 4 },
    { "atari", "bitmap", 2 },
    { "atari", "multicolor", 3 },
};

/* imgconv's --screen-mode, the project's mode define (z51c expands it): a platform's images
 * of the type `with` (NULL: all of them) are made for its screen. */
static const struct {
    const char *platform;
    const char *mode;
    const char *with;
} SCREEN_MODES[] = {
    { "amstradcpc", "CPC_MODE", NULL },
    { "msx", "MSX_SCREEN", "tiles" },
    { "sg1000", "SG_SCREEN", "tiles" },
    { "coleco", "COLECO_SCREEN", "tiles" },
    { "c64", "C64_SCREEN", "tiles" },
};

/* `r`'s line of the module (`dir`: the project's). */
/* The file `path` (absolute, or relative to the project's directory `dir`) as the module, in
 * <project>/build/<target>/<config>, names it: "../../../res/a.png", one outside the project
 * by its whole path; false, told, when a command could not name it (a ', a { or a "). */
bool IDEProjectResources::fromModule(const char *dir, const char *path, const char *what,
                                     CoreStrBuf *out)
{
    CoreStrBuf full;
    CoreStr    inside;
    core_strbuf_init(&full);
    core_path_resolve(&full, core_str_from_cstr(dir), core_str_from_cstr(path));
    inside = core_path_inside(core_strbuf_view(&full), core_str_from_cstr(dir));
    core_strbuf_clear(out);
    if (inside.len < full.len) {
        core_strbuf_append_cstr(out, "../../../");
    }
    core_strbuf_append_str(out, inside);
    core_strbuf_fini(&full);
    if (strchr(out->data, '\'') || strchr(out->data, '{') || strchr(out->data, '"')) {
        CoreStrBuf text;
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "resources: %s: a ', a { or a \" in its path", what);
        _problems.add(core_strbuf_cstr(&text));
        core_strbuf_fini(&text);
        return false;
    }
    return true;
}

/* `text`'s words (" --cell 16x16") added to `r`'s words and to its line */
static void addWords(IDEResource *r, CoreStrBuf *line, const char *text)
{
    const char *p = text, *end;
    core_strbuf_append_cstr(line, text);
    while (*p) {
        while (*p == ' ') {
            p++;
        }
        for (end = p; *end && *end != ' '; end++) {
        }
        if (end > p) {
            UIString word;
            word.set(p, (size_t)(end - p));
            r->words.add(word.cStr());
        }
        p = end;
    }
}

/* the file `absolute` added to `r`'s words, and to its line as the module names it */
static void addPath(IDEResource *r, CoreStrBuf *line, const char *absolute, const char *named)
{
    core_strbuf_append_fmt(line, " '%s'", named);
    r->words.add(absolute);
}

void IDEProjectResources::convert(IDEResource *r, const char *platform, const char *dir,
                                  const IDEResolvedConfig &props)
{
    CoreStrBuf line, path;
    size_t     i;
    const char *type = props.value("image.type") ? props.string("image.type") : "sprite";

    if (!_module) {
        _problems.add("resources: converted for Z51 only (D-143); C and assembly: copy or none");
        return;
    }
    core_strbuf_init(&line);
    core_strbuf_init(&path);
    if (!fromModule(dir, r->from.cStr(), r->file.cStr(), &path)) {
        /* (told) */
    } else if (props.string("resource.command")[0]) {
        r->own = command(r, props.string("resource.command"), path.data, &line);
    } else if (r->kind == IDE_RESOURCE_BINARY) {
        core_strbuf_append_fmt(&line, "const %s: byte[] = embed \"%s\"", r->name.cStr(),
                               path.data);
    } else if (r->kind == IDE_RESOURCE_PALETTE) {   /* in imgconv's run, a Palette */
        core_strbuf_append_fmt(&line, " '%s' --name %s", path.data, r->name.cStr());
        _palette = true;
    } else {
        CoreStrBuf words;
        core_strbuf_init(&words);
        addPath(r, &line, r->from.cStr(), path.data);
        core_strbuf_append_fmt(&words, " --name %s", r->name.cStr());
        for (i = 0; i < CORE_ARRAY_COUNT(SCREEN_MODES); i++) {
            if (strcmp(platform, SCREEN_MODES[i].platform) == 0 &&
                (!SCREEN_MODES[i].with || strcmp(type, SCREEN_MODES[i].with) == 0)) {
                core_strbuf_append_fmt(&words, " --screen-mode {%s}", SCREEN_MODES[i].mode);
            }
        }
        for (i = 0; i < CORE_ARRAY_COUNT(BITMAP_MODES); i++) {
            if (strcmp(platform, BITMAP_MODES[i].platform) == 0 &&
                strcmp(type, BITMAP_MODES[i].type) == 0) {
                core_strbuf_append_fmt(&words, " --screen-mode %d", BITMAP_MODES[i].mode);
            }
        }
        for (i = 0; i < CORE_ARRAY_COUNT(OPTIONS); i++) {
            const CoreJsonValue *v = props.value(OPTIONS[i].key);
            if (!v || (OPTIONS[i].with && strcmp(type, OPTIONS[i].with) != 0)) {
                continue;   /* another platform's, or not for this image */
            }
            if (v->type == CORE_JSON_STRING &&
                (OPTIONS[i].value ? strcmp(v->as.string.ptr, OPTIONS[i].value) == 0
                                  : props.origin(OPTIONS[i].key) != 0 && v->as.string.len > 0)) {
                core_strbuf_append_fmt(&words, OPTIONS[i].option, v->as.string.ptr);
            } else if (v->type == CORE_JSON_BOOL && v->as.boolean) {
                core_strbuf_append_cstr(&words, OPTIONS[i].option);
            } else if (v->type == CORE_JSON_NUMBER && props.origin(OPTIONS[i].key) != 0) {
                core_strbuf_append_fmt(&words, OPTIONS[i].option, props.number(OPTIONS[i].key));
            }
        }
        addWords(r, &line, core_strbuf_cstr(&words));
        if (props.value("image.paletteFile") && props.string("image.paletteFile")[0]) {
            CoreStrBuf file, whole;   /* a palette resource, by its project's path */
            core_strbuf_init(&file);
            core_strbuf_init(&whole);
            core_path_resolve(&whole, core_str_from_cstr(dir),
                              core_str_from_cstr(props.string("image.paletteFile")));
            if (fromModule(dir, props.string("image.paletteFile"), r->file.cStr(), &file)) {
                addWords(r, &line, " --palette-file");
                addPath(r, &line, core_strbuf_cstr(&whole), file.data);
            }
            core_strbuf_fini(&file);
            core_strbuf_fini(&whole);
        }
        core_strbuf_fini(&words);
        _sprites |= strcmp(type, "sprite") == 0;
        _palette |= props.flag("image.palette");
    }
    r->line.set(core_strbuf_cstr(&line));
    core_strbuf_fini(&line);
    core_strbuf_fini(&path);
}

/* `r`'s own command (its Command line property, D-144) made its line, `{file}` its path from
 * the module ('quoted'), `{name}` its name; false, told, when a '"' would end it */
bool IDEProjectResources::command(const IDEResource *r, const char *text, const char *path,
                                  CoreStrBuf *line)
{
    static const char FILE_WORD[] = "{file}", NAME_WORD[] = "{name}";
    const char       *p;
    if (strchr(text, '"')) {
        CoreStrBuf why;
        core_strbuf_init(&why);
        core_strbuf_append_fmt(&why, "resources: %s: a \" in its command line", r->file.cStr());
        _problems.add(core_strbuf_cstr(&why));
        core_strbuf_fini(&why);
        return false;
    }
    core_strbuf_append_cstr(line, "#include output \"");
    for (p = text; *p;) {
        if (strncmp(p, FILE_WORD, sizeof FILE_WORD - 1) == 0) {
            core_strbuf_append_fmt(line, "'%s'", path);
            p += sizeof FILE_WORD - 1;
        } else if (strncmp(p, NAME_WORD, sizeof NAME_WORD - 1) == 0) {
            core_strbuf_append_cstr(line, r->name.cStr());
            p += sizeof NAME_WORD - 1;
        } else {
            core_strbuf_append_char(line, *p++);
        }
    }
    core_strbuf_append_char(line, '"');
    return true;
}

void IDEProjectResources::module(CoreStrBuf *out) const
{
    int  i;
    bool images = false;
    core_strbuf_clear(out);
    core_strbuf_append_cstr(out, "// The project's resources, made by RIDE51 when it builds "
                                 "(D-143): import \"res\"\n");
    if (_sprites) {
        core_strbuf_append_cstr(out, "import \"sprites\"\n");
    }
    if (_palette) {
        core_strbuf_append_cstr(out, "import \"screen\"\n");
    }
    for (i = 0; i < count(); i++) {   /* a file's bytes, or its own command */
        if (!at(i).line.empty() && (at(i).kind == IDE_RESOURCE_BINARY || at(i).own)) {
            core_strbuf_append_fmt(out, "%s\n", at(i).line.cStr());
        }
    }
    for (i = 0; i < count(); i++) {   /* the images and palettes, all in one run (D-144) */
        if (!at(i).line.empty() && at(i).kind != IDE_RESOURCE_BINARY && !at(i).own) {
            if (!images) {
                core_strbuf_append_fmt(out, "#include output \"imgconv {machine} --set-name IMG%s",
                                       _set.cStr());
                images = true;
            }
            core_strbuf_append_cstr(out, at(i).line.cStr());
        }
    }
    if (images) {
        core_strbuf_append_cstr(out, "\"\n");
    }
}
