/*
 * emu/front/emu_input.c - The machine's controllers from keys and gamepads (see
 * emu_input.h).
 *
 * input.json:
 *   { "format": 1, "controllers": { "pad1": { "up": ["key:UP", "gamepad1:dpup", ""] } } }
 * a button's mappings in order, "" none; a controller or button not named keeps the
 * emulator's own.
 */
#include "emu/front/emu_input.h"

#include "app/config_store.h"
#include "app/dirs.h"
#include "core/alloc.h"
#include "core/path.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INPUT_FORMAT 1
#define KEY_PREFIX   "key:"
#define PAD_PREFIX   "gamepad"

typedef struct Bound {
    EmuMapping map[EMU_INPUT_BUTTONS][EMU_INPUT_MAPPINGS];
    uint32_t   held;
    bool       enabled;
    bool       keys;      /* its key mappings count */
} Bound;

struct EmuInput {
    const EmuController *controllers;
    int                  count;
    Bound               *bound;
    EmuInputSetFn        set;
    void                *user;
    uint8_t              keys[PLAT_SCANCODE_COUNT];   /* the host keys down */
    PlatGamepadState     pads[PLAT_GAMEPAD_MAX];
    uint32_t             pressed[PLAT_GAMEPAD_MAX];   /* pressed since emu_input_take_press */
    PlatGamepads        *gamepads;                    /* opened at the first poll */
    bool                 polled;
    CoreStrBuf           path;
};

static bool mapping_held(const EmuInput *in, const Bound *b, EmuMapping m)
{
    switch (m.kind) {
    case EMU_MAPPING_KEY:     return b->keys && in->keys[m.code] != 0;
    case EMU_MAPPING_GAMEPAD: return m.gamepad < PLAT_GAMEPAD_MAX &&
                                     (in->pads[m.gamepad].held >> m.code) & 1u;
    default:                  return false;
    }
}

/* What controller `c` holds again; its emulator told if it changed, or anyway (`moved`: a
 * gamepad's stick moved or one came or went, which emu_input_axis and emu_input_connected
 * read). */
static void update_moved(EmuInput *in, int c, bool moved)
{
    const Bound *b = &in->bound[c];
    uint32_t held = 0;
    int i, k;
    if (b->enabled) {
        for (i = 0; i < in->controllers[c].count; i++) {
            for (k = 0; k < EMU_INPUT_MAPPINGS; k++) {
                if (mapping_held(in, b, b->map[i][k])) {
                    held |= 1u << i;
                    break;
                }
            }
        }
    }
    if (held != in->bound[c].held || moved) {
        in->bound[c].held = held;
        in->set(in->user, c, held);
    }
}

static void update(EmuInput *in, int c)
{
    update_moved(in, c, true);   /* a mapping or an enabling: connected may change */
}

static void update_all(EmuInput *in, bool moved)
{
    int c;
    for (c = 0; c < in->count; c++) {
        update_moved(in, c, moved);
    }
}

void emu_input_reset(EmuInput *in, int c)
{
    int i;
    for (i = 0; i < in->controllers[c].count; i++) {
        memcpy(in->bound[c].map[i], in->controllers[c].buttons[i].defaults,
               sizeof in->bound[c].map[i]);
    }
    update(in, c);
}

EmuInput *emu_input_create(const char *program, const EmuController *controllers, int count,
                           EmuInputSetFn set, void *user)
{
    EmuInput *in = CORE_NEW(EmuInput);
    CoreError err;
    int c;
    in->controllers = controllers;
    in->count = count;
    in->bound = CORE_NEW_ARRAY(Bound, (size_t)count);
    in->set = set;
    in->user = user;
    core_strbuf_init(&in->path);
    for (c = 0; c < count; c++) {
        in->bound[c].enabled = true;
        in->bound[c].keys = true;
        emu_input_reset(in, c);
    }
    if (app_dir(APP_DIR_CONFIG, program, &in->path, &err) == CORE_STATUS_OK) {
        core_path_append(&in->path, CORE_STR_LIT("input.json"));
        if (!emu_input_load(in, &err)) {
            fprintf(stderr, "%s: %s\n", program, err.message);
        }
    }
    return in;
}

void emu_input_destroy(EmuInput *in)
{
    if (in != NULL) {
        plat_gamepads_close(in->gamepads);
        core_strbuf_fini(&in->path);
        core_free(in->bound);
        core_free(in);
    }
}

int emu_input_count(const EmuInput *in)
{
    return in->count;
}

const EmuController *emu_input_controller(const EmuInput *in, int c)
{
    return &in->controllers[c];
}

/* Whether host key `scancode` is mapped in an enabled controller. */
static bool key_taken(const EmuInput *in, unsigned scancode)
{
    int c, i, k;
    for (c = 0; c < in->count; c++) {
        const Bound *b = &in->bound[c];
        for (i = 0; b->enabled && b->keys && i < in->controllers[c].count; i++) {
            for (k = 0; k < EMU_INPUT_MAPPINGS; k++) {
                EmuMapping m = b->map[i][k];
                if (m.kind == EMU_MAPPING_KEY && m.code == scancode) {
                    return true;
                }
            }
        }
    }
    return false;
}

bool emu_input_key(EmuInput *in, unsigned scancode, bool down)
{
    if (scancode >= PLAT_SCANCODE_COUNT || !key_taken(in, scancode)) {
        return false;
    }
    in->keys[scancode] = down ? 1u : 0u;
    update_all(in, false);
    return true;
}

void emu_input_release_keys(EmuInput *in)
{
    memset(in->keys, 0, sizeof in->keys);
    update_all(in, false);
}

void emu_input_set_gamepads(EmuInput *in, const PlatGamepadState pads[PLAT_GAMEPAD_MAX])
{
    bool moved = false;
    int i;
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        in->pressed[i] |= pads[i].held & ~in->pads[i].held;
        moved = moved || pads[i].connected != in->pads[i].connected ||
                memcmp(pads[i].axes, in->pads[i].axes, sizeof pads[i].axes) != 0;
    }
    memcpy(in->pads, pads, sizeof in->pads);
    update_all(in, moved);
}

void emu_input_poll(EmuInput *in)
{
    PlatGamepadState pads[PLAT_GAMEPAD_MAX];
    if (!in->polled) {
        in->polled = true;
        in->gamepads = plat_gamepads_open();
    }
    if (in->gamepads != NULL) {
        plat_gamepads_poll(in->gamepads, pads);
        emu_input_set_gamepads(in, pads);
    }
}

void emu_input_enable(EmuInput *in, int c, bool on)
{
    in->bound[c].enabled = on;
    update(in, c);
}

void emu_input_enable_keys(EmuInput *in, int c, bool on)
{
    in->bound[c].keys = on;
    update(in, c);
}

uint32_t emu_input_held(const EmuInput *in, int c)
{
    return in->bound[c].held;
}

/* A stick's direction control: its axis and the sign of its way; false: another control. */
static bool stick_direction(unsigned control, PlatGamepadAxis *axis, int *sign)
{
    static const struct {
        PlatGamepadControl control;
        PlatGamepadAxis    axis;
        int                sign;
    } WAYS[] = {
        { PLAT_GAMEPAD_LEFT_UP, PLAT_GAMEPAD_AXIS_LEFT_Y, -1 },
        { PLAT_GAMEPAD_LEFT_DOWN, PLAT_GAMEPAD_AXIS_LEFT_Y, 1 },
        { PLAT_GAMEPAD_LEFT_LEFT, PLAT_GAMEPAD_AXIS_LEFT_X, -1 },
        { PLAT_GAMEPAD_LEFT_RIGHT, PLAT_GAMEPAD_AXIS_LEFT_X, 1 },
        { PLAT_GAMEPAD_RIGHT_UP, PLAT_GAMEPAD_AXIS_RIGHT_Y, -1 },
        { PLAT_GAMEPAD_RIGHT_DOWN, PLAT_GAMEPAD_AXIS_RIGHT_Y, 1 },
        { PLAT_GAMEPAD_RIGHT_LEFT, PLAT_GAMEPAD_AXIS_RIGHT_X, -1 },
        { PLAT_GAMEPAD_RIGHT_RIGHT, PLAT_GAMEPAD_AXIS_RIGHT_X, 1 },
    };
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(WAYS); i++) {
        if ((unsigned)WAYS[i].control == control) {
            *axis = WAYS[i].axis;
            *sign = WAYS[i].sign;
            return true;
        }
    }
    return false;
}

/* How far button `button` of controller `c` goes, 0..32767: the most of its mappings. */
static int button_amount(const EmuInput *in, int c, int button)
{
    int k, most = 0;
    for (k = 0; k < EMU_INPUT_MAPPINGS; k++) {
        EmuMapping m = in->bound[c].map[button][k];
        PlatGamepadAxis axis;
        int sign, v = 0;
        if (m.kind == EMU_MAPPING_GAMEPAD && m.gamepad < PLAT_GAMEPAD_MAX &&
            stick_direction(m.code, &axis, &sign)) {
            v = in->pads[m.gamepad].axes[axis] * sign;   /* any amount its way */
        } else if (mapping_held(in, &in->bound[c], m)) {
            v = PLAT_GAMEPAD_AXIS_MAX;
        }
        most = v > most ? v : most;
    }
    return most;
}

bool emu_input_connected(const EmuInput *in, int c)
{
    const Bound *b = &in->bound[c];
    int i, k;
    for (i = 0; b->enabled && i < in->controllers[c].count; i++) {
        for (k = 0; k < EMU_INPUT_MAPPINGS; k++) {
            EmuMapping m = b->map[i][k];
            if ((m.kind == EMU_MAPPING_KEY && b->keys) ||
                (m.kind == EMU_MAPPING_GAMEPAD && m.gamepad < PLAT_GAMEPAD_MAX &&
                 in->pads[m.gamepad].connected)) {
                return true;
            }
        }
    }
    return false;
}

int emu_input_axis(const EmuInput *in, int c, int less, int more)
{
    if (!in->bound[c].enabled) {
        return 0;
    }
    return button_amount(in, c, more) - button_amount(in, c, less);
}

EmuMapping emu_input_mapping(const EmuInput *in, int c, int button, int slot)
{
    return in->bound[c].map[button][slot];
}

void emu_input_set_mapping(EmuInput *in, int c, int button, int slot, EmuMapping mapping)
{
    in->bound[c].map[button][slot] = mapping;
    update(in, c);
}

void emu_mapping_describe(EmuMapping m, CoreStrBuf *out)
{
    switch (m.kind) {
    case EMU_MAPPING_KEY:
        core_strbuf_append_cstr(out, plat_scancode_label((PlatScancode)m.code));
        break;
    case EMU_MAPPING_GAMEPAD:
        core_strbuf_append_fmt(out, "Gamepad %u: %s", (unsigned)m.gamepad + 1u,
                               plat_gamepad_control_label((PlatGamepadControl)m.code));
        break;
    default: break;
    }
}

bool emu_input_take_press(EmuInput *in, EmuMapping *out)
{
    int i, bit;
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        for (bit = 0; in->pressed[i] != 0 && bit < PLAT_GAMEPAD_CONTROL_COUNT; bit++) {
            if ((in->pressed[i] >> bit) & 1u) {
                memset(in->pressed, 0, sizeof in->pressed);
                out->kind = EMU_MAPPING_GAMEPAD;
                out->gamepad = (uint8_t)i;
                out->code = (uint8_t)bit;
                return true;
            }
        }
    }
    return false;
}

/* ---- input.json --------------------------------------------------------------------- */

/* A mapping as input.json writes it ("" none). */
static void mapping_text(EmuMapping m, CoreStrBuf *out)
{
    if (m.kind == EMU_MAPPING_KEY) {
        core_strbuf_append_fmt(out, KEY_PREFIX "%s", plat_scancode_name((PlatScancode)m.code));
    } else if (m.kind == EMU_MAPPING_GAMEPAD) {
        core_strbuf_append_fmt(out, PAD_PREFIX "%u:%s", (unsigned)m.gamepad + 1u,
                               plat_gamepad_control_id((PlatGamepadControl)m.code));
    }
}

/* A mapping from input.json's text; false if it is none of them. */
static bool mapping_parse(const char *text, EmuMapping *out)
{
    size_t n = strlen(PAD_PREFIX);
    PlatGamepadControl control;
    memset(out, 0, sizeof *out);
    if (text[0] == '\0') {
        return true;
    }
    if (strncmp(text, KEY_PREFIX, strlen(KEY_PREFIX)) == 0) {
        PlatScancode sc = plat_scancode_from_name(text + strlen(KEY_PREFIX));
        out->kind = EMU_MAPPING_KEY;
        out->code = (uint8_t)sc;
        return sc != PLAT_SCANCODE_UNKNOWN;
    }
    if (strncmp(text, PAD_PREFIX, n) == 0 && text[n] >= '1' &&
        text[n] < '1' + PLAT_GAMEPAD_MAX && text[n + 1] == ':' &&
        plat_gamepad_control_from_id(text + n + 2, &control)) {
        out->kind = EMU_MAPPING_GAMEPAD;
        out->gamepad = (uint8_t)(text[n] - '1');
        out->code = (uint8_t)control;
        return true;
    }
    return false;
}

static int find_controller(const EmuInput *in, const char *id)
{
    int c;
    for (c = 0; c < in->count; c++) {
        if (strcmp(in->controllers[c].id, id) == 0) {
            return c;
        }
    }
    return -1;
}

static int find_button(const EmuController *controller, const char *id)
{
    int i;
    for (i = 0; i < controller->count; i++) {
        if (strcmp(controller->buttons[i].id, id) == 0) {
            return i;
        }
    }
    return -1;
}

/* The mappings `doc` names into `in` (each read whole before it is kept); false with why. */
static bool read_document(EmuInput *in, const CoreJsonValue *doc, CoreError *err)
{
    const CoreJsonValue *all = core_json_object_get(doc, "controllers");
    size_t i, j, k;
    if (all == NULL) {
        return true;
    }
    if (all->type != CORE_JSON_OBJECT) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: \"controllers\" is not an object",
                       core_strbuf_cstr(&in->path));
        return false;
    }
    for (i = 0; i < all->as.object.count; i++) {
        const CoreJsonMember *cm = &all->as.object.members[i];
        int c = find_controller(in, cm->key.ptr);
        if (c < 0 || cm->value->type != CORE_JSON_OBJECT) {
            continue;   /* another version's controller */
        }
        for (j = 0; j < cm->value->as.object.count; j++) {
            const CoreJsonMember *bm = &cm->value->as.object.members[j];
            int b = find_button(&in->controllers[c], bm->key.ptr);
            EmuMapping read[EMU_INPUT_MAPPINGS];
            if (b < 0) {
                continue;
            }
            if (bm->value->type != CORE_JSON_ARRAY ||
                bm->value->as.array.count > EMU_INPUT_MAPPINGS) {
                core_error_set(err, CORE_STATUS_PARSE_ERROR,
                               "%s:%u: a button's mappings are a list of at most %d",
                               core_strbuf_cstr(&in->path), (unsigned)bm->value->line,
                               EMU_INPUT_MAPPINGS);
                return false;
            }
            memset(read, 0, sizeof read);
            for (k = 0; k < bm->value->as.array.count; k++) {
                const CoreJsonValue *v = bm->value->as.array.items[k];
                if (v->type != CORE_JSON_STRING || !mapping_parse(v->as.string.ptr, &read[k])) {
                    core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s:%u: not a mapping",
                                   core_strbuf_cstr(&in->path), (unsigned)v->line);
                    return false;
                }
            }
            memcpy(in->bound[c].map[b], read, sizeof read);
        }
    }
    return true;
}

void emu_input_set_path(EmuInput *in, const char *path)
{
    core_strbuf_clear(&in->path);
    core_strbuf_append_cstr(&in->path, path);
}

bool emu_input_load(EmuInput *in, CoreError *err)
{
    AppConfigSpec spec;
    CoreArena arena;
    const CoreJsonValue *doc = NULL;
    bool ok = true;
    int c;
    memset(&spec, 0, sizeof spec);
    spec.path = core_strbuf_cstr(&in->path);
    spec.current_format = INPUT_FORMAT;
    core_arena_init(&arena, 0);
    for (c = 0; c < in->count; c++) {
        emu_input_reset(in, c);
    }
    switch (app_config_load(&spec, &arena, &doc, err)) {
    case APP_CONFIG_LOADED:
        ok = read_document(in, doc, err);
        if (!ok) {
            for (c = 0; c < in->count; c++) {
                emu_input_reset(in, c);
            }
        }
        break;
    case APP_CONFIG_DEFAULTS: break;
    default:                  ok = false; break;   /* set aside, or newer: the defaults */
    }
    core_arena_fini(&arena);
    update_all(in, false);
    return ok;
}

static void write_document(CoreJsonWriter *w, void *user)
{
    const EmuInput *in = (const EmuInput *)user;
    CoreStrBuf text;
    int c, i, k;
    core_strbuf_init(&text);
    core_json_write_key(w, CORE_STR_LIT("controllers"));
    core_json_write_begin_object(w);
    for (c = 0; c < in->count; c++) {
        const EmuController *controller = &in->controllers[c];
        core_json_write_key(w, core_str_from_cstr(controller->id));
        core_json_write_begin_object(w);
        for (i = 0; i < controller->count; i++) {
            core_json_write_key(w, core_str_from_cstr(controller->buttons[i].id));
            core_json_write_begin_array(w);
            for (k = 0; k < EMU_INPUT_MAPPINGS; k++) {
                core_strbuf_clear(&text);
                mapping_text(in->bound[c].map[i][k], &text);
                core_json_write_string(w, core_str_make(core_strbuf_cstr(&text), text.len));
            }
            core_json_write_end_array(w);
        }
        core_json_write_end_object(w);
    }
    core_json_write_end_object(w);
    core_strbuf_fini(&text);
}

CoreStatus emu_input_save(const EmuInput *in, CoreError *err)
{
    AppConfigSpec spec;
    memset(&spec, 0, sizeof spec);
    spec.path = core_strbuf_cstr(&in->path);
    spec.current_format = INPUT_FORMAT;
    return app_config_save(&spec, write_document, (void *)in, err);
}
