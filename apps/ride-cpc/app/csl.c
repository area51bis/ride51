/*
 * apps/ride-cpc/app/csl.c - CSL scripts (see ride_cpc.h): Longshot's Cpc Script
 * Language 1.5, and the SSM codes a program sends while one runs.
 */
#include "ride_cpc.h"

#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "emu/cpc/cpc_snapshot.h"
#include "plat/fs.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CSL_VERSION      "1.5"
#define DEFAULT_KEY_US   19968u          /* key_delay's default: a frame */
#define MAX_ARGS         12u
#define MAX_DEPTH        8u              /* csl_load nesting */
#define WAIT_STEP        256u            /* T-states between looks while waiting for an event */
#define EVENT_LIMIT      600u            /* emulated seconds a wait_* waits at most */

typedef struct Csl {
    Front      *f;
    CoreStrBuf  dirs[5];                 /* disk, tape, snapshot, screenshot, the scripts' */
    CoreStrBuf  screenshot_name, snapshot_name;
    uint32_t    key_press, key_gap, key_after_cr;   /* µs */
    uint8_t     seen[65536 / 8];         /* SSM codes since the last wait_ssm, a bit each */
    unsigned    shots;                   /* screenshots taken */
    CoreError  *err;
    unsigned    depth;
} Csl;

enum { DIR_DISK, DIR_TAPE, DIR_SNAPSHOT, DIR_SCREENSHOT, DIR_SCRIPT };

static bool fail(Csl *c, const char *why)
{
    core_error_set(c->err, CORE_STATUS_INVALID_ARGUMENT, "%s", why);
    return false;
}

/* ---- Output -------------------------------------------------------------------------- */

/* `name` (no extension) in the screenshots' or snapshots' folder, with `ext`. */
static void out_path(Csl *c, unsigned dir, const char *name, const char *ext, CoreStrBuf *out)
{
    core_strbuf_clear(out);
    core_strbuf_append_cstr(out, core_strbuf_cstr(&c->dirs[dir]));
    core_path_append(out, core_str_from_cstr(name));
    core_strbuf_append_cstr(out, ext);
}

static bool screenshot(Csl *c, const char *name)
{
    CoreStrBuf path;
    bool ok;
    core_strbuf_init(&path);
    out_path(c, DIR_SCREENSHOT, name, ".png", &path);
    ok = front_save_picture(c->f, core_strbuf_cstr(&path), c->err);
    core_strbuf_fini(&path);
    c->shots += ok ? 1u : 0u;
    return ok;
}

static bool snapshot(Csl *c, const char *name)
{
    CoreStrBuf path;
    bool ok;
    core_strbuf_init(&path);
    out_path(c, DIR_SNAPSHOT, name, ".sna", &path);
    ok = front_save(c->f, core_strbuf_cstr(&path), c->err);
    core_strbuf_fini(&path);
    return ok;
}

/* The default names: <emulator>_<CRTC>_<HHLL> (the SSM standard's). */
static void default_name(const Csl *c, unsigned code, char *out, size_t size)
{
    snprintf(out, size, "RIDE_CPC_%u_%04X", c->f->crtc, code);
}

/* An SSM code: a screenshot (FFFE: named by screenshot_name), a snapshot
 * (FFFF), kept for wait_ssm. */
static void on_ssm(void *user, unsigned code)
{
    Csl *c = (Csl *)user;
    char name[32];
    c->seen[code >> 3] |= (uint8_t)(1u << (code & 7u));
    default_name(c, code, name, sizeof name);
    if (code == 0xFFFFu) {
        snapshot(c, c->snapshot_name.len > 0 ? core_strbuf_cstr(&c->snapshot_name) : name);
    } else if (code == 0xFFFEu) {
        screenshot(c, c->screenshot_name.len > 0 ? core_strbuf_cstr(&c->screenshot_name) : name);
    } else if (code != 0 && (code >> 8) != 0xFFu) {
        screenshot(c, name);
    }
}

/* ---- Running -------------------------------------------------------------------------- */

static void run_us(Csl *c, uint32_t us)
{
    CpcMachine *m = c->f->m;
    cpc_machine_run(m, cpc_machine_now(m) + (EmuTime)us * (CPC_CPU_HZ / 1000000u));
}

/* Runs until `done` says so, looking every WAIT_STEP T-states; false
 * when it has not after EVENT_LIMIT emulated seconds. */
static bool run_until(Csl *c, bool (*done)(Csl *c, void *state), void *state)
{
    EmuTime limit = cpc_machine_now(c->f->m) + (EmuTime)EVENT_LIMIT * CPC_CPU_HZ;
    while (!done(c, state)) {
        CpcMachine *m = c->f->m;
        if (cpc_machine_now(m) >= limit) {
            return fail(c, "what it waits for has not come in 10 minutes");
        }
        cpc_machine_run(m, cpc_machine_now(m) + WAIT_STEP);
    }
    return true;
}

/* ---- Arguments -------------------------------------------------------------------------- */

typedef struct Args {
    const char *v[MAX_ARGS];
    unsigned    n;
} Args;

/* A quote opening a string at `p`: its length, and the quote that closes
 * it (' or ", or the typographic ones the standard's text uses: U+2018
 * closed by U+2019, U+201C by U+201D). */
static bool quote_at(const char *p, size_t *len, const char **close)
{
    static const struct {
        const char *open, *close;
    } QUOTES[] = {
        { "'", "'" }, { "\"", "\"" },
        { "\xE2\x80\x98", "\xE2\x80\x99" }, { "\xE2\x80\x9C", "\xE2\x80\x9D" },
    };
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(QUOTES); i++) {
        if (strncmp(p, QUOTES[i].open, strlen(QUOTES[i].open)) == 0) {
            *len = strlen(QUOTES[i].open);
            *close = QUOTES[i].close;
            return true;
        }
    }
    return false;
}

/* Splits `line` (modified) into words; a quoted string is one, without its
 * quotes; ';' starts a comment. */
static void split(char *line, Args *a)
{
    char *p = line;
    a->n = 0;
    for (;;) {
        size_t q;
        const char *close;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
            p++;
        }
        if (*p == '\0' || *p == ';' || a->n == MAX_ARGS) {
            return;
        }
        if (quote_at(p, &q, &close)) {
            char *end = strstr(p + q, close);
            a->v[a->n++] = p + q;
            if (end == NULL) {
                return;
            }
            *end = '\0';
            p = end + strlen(close);
        } else {
            a->v[a->n++] = p;
            while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && *p != ';') {
                p++;
            }
            if (*p == '\0' || *p == ';') {
                *p = '\0';
                return;
            }
            *p++ = '\0';
        }
    }
}

static bool number(Csl *c, const char *text, unsigned long *value)
{
    char *end;
    *value = strtoul(text, &end, 0);
    return *text != '\0' && *end == '\0' ? true : fail(c, "not a number");
}

/* A file named in the script: in `dir`'s folder (the script's by default). */
static void file_in(Csl *c, unsigned dir, const char *name, CoreStrBuf *out)
{
    core_strbuf_clear(out);
    core_strbuf_append_cstr(out, core_strbuf_cstr(&c->dirs[dir]));
    core_path_append(out, core_str_from_cstr(name));
}

/* ---- Keys ----------------------------------------------------------------------------------- */

static const struct {
    const char *code;
    CpcKey      key;
} SPECIAL_KEYS[] = {
    { "ESC", CPC_KEY_ESC },     { "TAB", CPC_KEY_TAB },     { "CAP", CPC_KEY_CAPS_LOCK },
    { "SHI", CPC_KEY_SHIFT },   { "CTR", CPC_KEY_CONTROL }, { "COP", CPC_KEY_COPY },
    { "CLR", CPC_KEY_CLR },     { "DEL", CPC_KEY_DEL },     { "RET", CPC_KEY_RETURN },
    { "ENT", CPC_KEY_ENTER },   { "ARL", CPC_KEY_LEFT },    { "ARR", CPC_KEY_RIGHT },
    { "ARU", CPC_KEY_UP },      { "ARD", CPC_KEY_DOWN },    { "FN0", CPC_KEY_F0 },
    { "FN1", CPC_KEY_F1 },      { "FN2", CPC_KEY_F2 },      { "FN3", CPC_KEY_F3 },
    { "FN4", CPC_KEY_F4 },      { "FN5", CPC_KEY_F5 },      { "FN6", CPC_KEY_F6 },
    { "FN7", CPC_KEY_F7 },      { "FN8", CPC_KEY_F8 },      { "FN9", CPC_KEY_F9 },
};

/* The characters \( gives: \({) \(}) \(\) \('). */
static const char ESCAPED[] = "{}\\'";

typedef struct KeyGroup {
    CpcKey   keys[8];
    unsigned count;
    bool     return_key;         /* RETURN or ENTER: key_delay's delay after a CR */
    bool     no_gap;             /* \(KOF) after it */
} KeyGroup;

static void add_key(KeyGroup *g, CpcKey key)
{
    if (g->count < CORE_ARRAY_COUNT(g->keys)) {
        g->keys[g->count++] = key;
    }
    g->return_key |= key == CPC_KEY_RETURN || key == CPC_KEY_ENTER;
}

/* One key of `text` (a character or a \(code)) into `g`; where it ends. */
static const char *read_key(const char *text, KeyGroup *g, bool *kof)
{
    size_t i;
    *kof = false;
    if (text[0] == '\\' && text[1] == '(') {
        const char *end = strchr(text + 2, ')');
        size_t len;
        if (end == NULL) {
            return text + 1;
        }
        len = (size_t)(end - (text + 2));
        if (len == 1 && strchr(ESCAPED, text[2]) != NULL) {
            CpcKey first, second;
            if (cpc_keys_of_char(text[2], &first, &second)) {
                add_key(g, first);
                if (second != CPC_KEY_COUNT) {
                    add_key(g, second);
                }
            }
            return end + 1;
        }
        if (len == 3 && strncmp(text + 2, "KOF", 3) == 0) {
            *kof = true;
            return end + 1;
        }
        for (i = 0; i < CORE_ARRAY_COUNT(SPECIAL_KEYS); i++) {
            if (len == 3 && strncmp(text + 2, SPECIAL_KEYS[i].code, 3) == 0) {
                add_key(g, SPECIAL_KEYS[i].key);
            }
        }
        return end + 1;
    }
    {
        CpcKey first, second;
        if (cpc_keys_of_char(text[0], &first, &second)) {
            add_key(g, first);
            if (second != CPC_KEY_COUNT) {
                add_key(g, second);
            }
        }
    }
    return text + 1;
}

/* Presses a group of keys for key_delay's press time, then the gap. */
static void press(Csl *c, const KeyGroup *g)
{
    unsigned i;
    if (g->count == 0) {
        return;
    }
    for (i = 0; i < g->count; i++) {
        cpc_machine_set_key(c->f->m, g->keys[i], true);
    }
    run_us(c, c->key_press);
    for (i = 0; i < g->count; i++) {
        cpc_machine_set_key(c->f->m, g->keys[i], false);
    }
    if (!g->no_gap) {
        run_us(c, g->return_key ? c->key_after_cr : c->key_gap);
    }
}

/* key_output's text: characters, \(codes), {groups pressed together}. */
static void type_text(Csl *c, const char *text)
{
    while (*text != '\0') {
        KeyGroup g;
        bool kof;
        memset(&g, 0, sizeof g);
        if (*text == '{') {
            text++;
            while (*text != '\0' && *text != '}') {
                text = read_key(text, &g, &kof);
            }
            text += *text == '}' ? 1 : 0;
        } else {
            text = read_key(text, &g, &kof);
        }
        if (text[0] == '\\' && strncmp(text, "\\(KOF)", 6) == 0) {
            g.no_gap = true;
            text += 6;
        }
        press(c, &g);
    }
}

/* ---- Instructions ------------------------------------------------------------------------- */

static bool run_file(Csl *c, const char *path);

static bool i_version(Csl *c, const Args *a)
{
    (void)c;
    (void)a;
    return true;
}

static bool i_reset(Csl *c, const Args *a)
{
    if (a->n > 1 && strcmp(a->v[1], "soft") == 0) {
        cpc_machine_reset(c->f->m);
    } else {
        cpc_machine_power_on(c->f->m);
    }
    return true;
}

/* The machine made again (another CRTC or model): the SSM codes still told. */
static bool remake(Csl *c, const CpcModel *model)
{
    if (!front_make_machine(c->f, model, c->err)) {
        return false;
    }
    cpc_machine_set_ssm(c->f->m, on_ssm, c);
    return true;
}

static bool i_crtc(Csl *c, const Args *a)
{
    const char *v = a->v[1];
    if (v[0] < '0' || v[0] > '4' || (v[1] != '\0' && !(v[0] == '1' && (v[1] == 'A' ||
                                                                         v[1] == 'B') &&
                                                       v[2] == '\0'))) {
        return fail(c, "a CRTC ride-cpc has not (0-4, 1A, 1B)");
    }
    c->f->crtc = (unsigned)(v[0] - '0');
    return remake(c, c->f->m->model);
}

static bool i_model(Csl *c, const Args *a)
{
    unsigned long n;
    const CpcModel *model;
    unsigned i;
    if (!number(c, a->v[1], &n)) {
        return false;
    }
    for (i = 0; (model = cpc_model_at(i)) != NULL; i++) {
        if (model->snapshot_model == n) {
            return remake(c, model);
        }
    }
    return fail(c, "a model ride-cpc has not (0: 464, 2: 6128)");
}

static bool i_unsupported(Csl *c, const Args *a)
{
    (void)a;
    return fail(c, "not supported by ride-cpc (one Gate Array, no expansions, its own ROMs)");
}

static bool i_dir(Csl *c, unsigned dir, const Args *a)
{
    core_strbuf_clear(&c->dirs[dir]);
    core_strbuf_append_cstr(&c->dirs[dir], a->v[1]);
    return true;
}

static bool i_disk_dir(Csl *c, const Args *a) { return i_dir(c, DIR_DISK, a); }
static bool i_tape_dir(Csl *c, const Args *a) { return i_dir(c, DIR_TAPE, a); }
static bool i_snapshot_dir(Csl *c, const Args *a) { return i_dir(c, DIR_SNAPSHOT, a); }
static bool i_screenshot_dir(Csl *c, const Args *a)
{
    return i_dir(c, DIR_SCREENSHOT, a) &&
           plat_dir_create_all(core_strbuf_cstr(&c->dirs[DIR_SCREENSHOT]), c->err) ==
               CORE_STATUS_OK;
}

static bool i_disk_insert(Csl *c, const Args *a)
{
    unsigned drive = a->n > 2 && toupper((unsigned char)a->v[1][0]) == 'B' ? 1u : 0u;
    CoreStrBuf path;
    bool ok;
    core_strbuf_init(&path);
    file_in(c, DIR_DISK, a->v[a->n - 1], &path);
    ok = front_insert_disk(c->f, drive, core_strbuf_cstr(&path), NULL, c->err);
    core_strbuf_fini(&path);
    cpc_machine_set_ssm(c->f->m, on_ssm, c);   /* a 464 may have been made a 6128 */
    return ok;
}

static bool i_tape_insert(Csl *c, const Args *a)
{
    CoreStrBuf path;
    bool ok;
    core_strbuf_init(&path);
    file_in(c, DIR_TAPE, a->v[1], &path);
    ok = front_open(c->f, core_strbuf_cstr(&path), NULL, false, NULL, c->err);
    core_strbuf_fini(&path);
    return ok;
}

static bool i_tape_play(Csl *c, const Args *a)
{
    (void)a;
    cpc_machine_press_play(c->f->m, true);
    return true;
}

static bool i_tape_stop(Csl *c, const Args *a)
{
    (void)a;
    cpc_machine_press_play(c->f->m, false);
    return true;
}

static bool i_tape_rewind(Csl *c, const Args *a)
{
    (void)a;
    cpc_machine_press_play(c->f->m, false);
    tape_rewind(&c->f->m->tape);
    return true;
}

static bool i_snapshot_load(Csl *c, const Args *a)
{
    CoreStrBuf path;
    bool ok;
    core_strbuf_init(&path);
    file_in(c, DIR_SNAPSHOT, a->v[1], &path);
    ok = front_open(c->f, core_strbuf_cstr(&path), NULL, false, NULL, c->err);
    core_strbuf_fini(&path);
    cpc_machine_set_ssm(c->f->m, on_ssm, c);
    return ok;
}

static bool i_key_delay(Csl *c, const Args *a)
{
    unsigned long press, gap, cr;
    if (!number(c, a->v[1], &press) || !number(c, a->v[2], &gap)) {
        return false;
    }
    cr = gap;
    if (a->n > 3 && !number(c, a->v[3], &cr)) {
        return false;
    }
    c->key_press = (uint32_t)press;
    c->key_gap = (uint32_t)gap;
    c->key_after_cr = (uint32_t)cr;
    return true;
}

static bool i_key_output(Csl *c, const Args *a)
{
    type_text(c, a->v[1]);
    return true;
}

static bool i_key_from_file(Csl *c, const Args *a)
{
    char *text = NULL;
    size_t size = 0;
    CoreStrBuf path, plain;
    size_t i;
    core_strbuf_init(&path);
    core_strbuf_init(&plain);
    file_in(c, DIR_DISK, a->v[1], &path);
    if (plat_file_read_all(core_strbuf_cstr(&path), &text, &size, c->err) != CORE_STATUS_OK) {
        core_strbuf_fini(&path);
        core_strbuf_fini(&plain);
        return false;
    }
    for (i = 0; i < size; i++) {        /* the file's characters as they are */
        if (text[i] == '\n') {
            core_strbuf_append_cstr(&plain, "\\(RET)");
        } else if (text[i] != '\r') {
            core_strbuf_append_char(&plain, text[i]);
        }
    }
    type_text(c, core_strbuf_cstr(&plain));
    core_free(text);
    core_strbuf_fini(&path);
    core_strbuf_fini(&plain);
    return true;
}

static bool i_keyboard_write(Csl *c, const Args *a)
{
    char *rows = (char *)a->v[1];
    unsigned i;
    for (i = 0; i < CPC_KEY_ROWS; i++) {
        char *end;
        unsigned long value = strtoul(rows, &end, 0);
        if (end == rows) {
            return fail(c, "ten row values");
        }
        c->f->m->keys[i] = (uint8_t)~value;
        rows = *end == ',' ? end + 1 : end;
    }
    return true;
}

static bool i_wait(Csl *c, const Args *a)
{
    unsigned long us;
    if (!number(c, a->v[1], &us)) {
        return false;
    }
    run_us(c, (uint32_t)us);
    return true;
}

static bool motor_turned(Csl *c, void *state)
{
    unsigned *phase = (unsigned *)state;     /* even: off, waiting on; odd: on, waiting off */
    bool on = c->f->m->upd.motor;
    if ((*phase & 1u) == 0 && on) {
        (*phase)++;
    } else if ((*phase & 1u) == 1 && !on) {
        (*phase)++;
    }
    return *phase >= 2u * phase[1];
}

static bool i_wait_drive(Csl *c, const Args *a)
{
    unsigned long n = 1;
    unsigned state[2];
    if (a->n > 1 && !number(c, a->v[1], &n)) {
        return false;
    }
    state[0] = 0;
    state[1] = (unsigned)n;
    return run_until(c, motor_turned, state);
}

static bool vsync_rose(Csl *c, void *state)
{
    bool *seen_off = (bool *)state, vsync = c->f->m->crtc.vsync;
    if (!vsync) {
        *seen_off = true;
    }
    return *seen_off && vsync;
}

static bool i_wait_vsync(Csl *c, const Args *a)
{
    bool seen_off = false;
    (void)a;
    return run_until(c, vsync_rose, &seen_off);
}

static bool ssm_seen(Csl *c, void *state)
{
    unsigned code = *(unsigned *)state;
    return (c->seen[code >> 3] >> (code & 7u)) & 1u;
}

/* Waits for `code`, which may have come already since the last wait (a
 * program faster than the script's delays); then forgets what came. */
static bool wait_ssm(Csl *c, unsigned code)
{
    bool ok = run_until(c, ssm_seen, &code);
    memset(c->seen, 0, sizeof c->seen);
    return ok;
}

static bool i_wait_ssm0000(Csl *c, const Args *a)
{
    (void)a;
    return wait_ssm(c, 0);
}

static bool i_wait_ssm(Csl *c, const Args *a)
{
    unsigned long code;
    return number(c, a->v[1], &code) && wait_ssm(c, (unsigned)code & 0xFFFFu);
}

static bool i_screenshot_name(Csl *c, const Args *a)
{
    core_strbuf_clear(&c->screenshot_name);
    core_strbuf_append_cstr(&c->screenshot_name, a->v[1]);
    return true;
}

static bool i_snapshot_name(Csl *c, const Args *a)
{
    core_strbuf_clear(&c->snapshot_name);
    core_strbuf_append_cstr(&c->snapshot_name, a->v[1]);
    return true;
}

static const char *named(const CoreStrBuf *name, const char *fallback)
{
    return name->len > 0 ? core_strbuf_cstr(name) : fallback;
}

static bool i_screenshot(Csl *c, const Args *a)
{
    char name[32];
    bool seen_off = false;
    if (a->n > 1 && !run_until(c, vsync_rose, &seen_off)) {
        return false;
    }
    default_name(c, 0xFFFEu, name, sizeof name);
    return screenshot(c, named(&c->screenshot_name, name));
}

static bool i_snapshot(Csl *c, const Args *a)
{
    char name[32];
    bool seen_off = false;
    if (a->n > 1 && !run_until(c, vsync_rose, &seen_off)) {
        return false;
    }
    default_name(c, 0xFFFFu, name, sizeof name);
    return snapshot(c, named(&c->snapshot_name, name));
}

static bool i_snapshot_version(Csl *c, const Args *a)
{
    return strcmp(a->v[1], "3") == 0 ? true : fail(c, "ride-cpc saves snapshots of version 3");
}

/* A script csl_load names: in the scripts' folder, as given or with the
 * extension .CSL or .csl. */
static bool i_csl_load(Csl *c, const Args *a)
{
    static const char *const EXTENSIONS[] = { "", ".CSL", ".csl" };
    CoreStrBuf path;
    PlatFileInfo info;
    unsigned i;
    bool ok;
    if (c->depth >= MAX_DEPTH) {
        return fail(c, "csl_load nested too deeply");
    }
    core_strbuf_init(&path);
    for (i = 0; i < CORE_ARRAY_COUNT(EXTENSIONS); i++) {
        file_in(c, DIR_SCRIPT, a->v[1], &path);
        core_strbuf_append_cstr(&path, EXTENSIONS[i]);
        if (plat_file_info(core_strbuf_cstr(&path), &info, NULL) == CORE_STATUS_OK) {
            break;
        }
    }
    c->depth++;
    ok = run_file(c, core_strbuf_cstr(&path));
    c->depth--;
    core_strbuf_fini(&path);
    return ok;
}

/* The instructions: their names, the arguments they need at least. */
static const struct {
    const char *name;
    unsigned    args;
    bool      (*run)(Csl *c, const Args *a);
} INSTRUCTIONS[] = {
    { "csl_version", 1, i_version },          { "reset", 0, i_reset },
    { "crtc_select", 1, i_crtc },             { "cpc_model", 1, i_model },
    { "gate_array", 1, i_unsupported },       { "memory_exp", 1, i_unsupported },
    { "rom_dir", 1, i_unsupported },          { "rom_config", 3, i_unsupported },
    { "disk_insert", 1, i_disk_insert },      { "disk_dir", 1, i_disk_dir },
    { "tape_insert", 1, i_tape_insert },      { "tape_dir", 1, i_tape_dir },
    { "tape_play", 0, i_tape_play },          { "tape_stop", 0, i_tape_stop },
    { "tape_rewind", 0, i_tape_rewind },      { "snapshot_load", 1, i_snapshot_load },
    { "snapshot_dir", 1, i_snapshot_dir },    { "key_delay", 2, i_key_delay },
    { "key_output", 1, i_key_output },        { "key_from_file", 1, i_key_from_file },
    { "keyboard_write", 1, i_keyboard_write }, { "wait", 1, i_wait },
    { "wait_driveonoff", 0, i_wait_drive },   { "wait_vsyncoffon", 0, i_wait_vsync },
    { "wait_ssm0000", 0, i_wait_ssm0000 },    { "wait_ssm", 1, i_wait_ssm },
    { "screenshot_name", 1, i_screenshot_name }, { "screenshot_dir", 1, i_screenshot_dir },
    { "screenshot", 0, i_screenshot },        { "snapshot_name", 1, i_snapshot_name },
    { "snapshot", 0, i_snapshot },            { "snapshot_version", 1, i_snapshot_version },
    { "csl_load", 1, i_csl_load },
};

/* One line; false with why in c->err. */
static bool run_line(Csl *c, char *line)
{
    Args a;
    unsigned i;
    split(line, &a);
    if (a.n == 0) {
        return true;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(INSTRUCTIONS); i++) {
        if (core_str_eq_nocase(core_str_from_cstr(INSTRUCTIONS[i].name),
                               core_str_from_cstr(a.v[0]))) {
            if (a.n - 1 < INSTRUCTIONS[i].args) {
                return fail(c, "a value missing");
            }
            return INSTRUCTIONS[i].run(c, &a);
        }
    }
    return fail(c, "not a CSL instruction");
}

static bool run_file(Csl *c, const char *path)
{
    char *text = NULL;
    size_t size = 0, at = 0;
    unsigned number = 0;
    bool ok = true;
    if (plat_file_read_all(path, &text, &size, c->err) != CORE_STATUS_OK) {
        return false;
    }
    while (ok && at < size) {
        size_t end = at;
        char *line;
        while (end < size && text[end] != '\n') {
            end++;
        }
        line = (char *)core_alloc(end - at + 1);
        memcpy(line, text + at, end - at);
        line[end - at] = '\0';
        number++;
        ok = run_line(c, line);
        if (!ok) {
            CoreError why = *c->err;
            core_error_set(c->err, why.code, "%s:%u: %.*s: %s (CSL %s)", path, number,
                           (int)(end - at), text + at, why.message, CSL_VERSION);
        }
        core_free(line);
        at = end + 1;
    }
    core_free(text);
    return ok;
}

bool csl_run(Front *f, const char *path, const char *screenshots, CoreError *err)
{
    Csl c;
    CoreStr dir = core_path_parent(core_str_from_cstr(path));
    unsigned i;
    bool ok;
    memset(&c, 0, sizeof c);
    c.f = f;
    c.err = err;
    c.key_press = c.key_gap = c.key_after_cr = DEFAULT_KEY_US;
    for (i = 0; i < CORE_ARRAY_COUNT(c.dirs); i++) {
        core_strbuf_init(&c.dirs[i]);
        core_strbuf_append(&c.dirs[i], dir.ptr, dir.len);
    }
    if (screenshots != NULL) {
        core_strbuf_clear(&c.dirs[DIR_SCREENSHOT]);
        core_strbuf_append_cstr(&c.dirs[DIR_SCREENSHOT], screenshots);
        if (plat_dir_create_all(screenshots, err) != CORE_STATUS_OK) {
            return false;
        }
    }
    core_strbuf_init(&c.screenshot_name);
    core_strbuf_init(&c.snapshot_name);
    cpc_machine_set_ssm(f->m, on_ssm, &c);
    ok = run_file(&c, path);
    cpc_machine_set_ssm(f->m, NULL, NULL);
    for (i = 0; i < CORE_ARRAY_COUNT(c.dirs); i++) {
        core_strbuf_fini(&c.dirs[i]);
    }
    core_strbuf_fini(&c.screenshot_name);
    core_strbuf_fini(&c.snapshot_name);
    return ok;
}
