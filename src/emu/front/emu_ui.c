/*
 * emu/front/emu_ui.c - An emulator's description (D-135, emu_front.h): its settings read
 * from data/emulators/<program>.json and common.json, its commands and menus kept for the
 * window.
 */
#include "emu/front/emu_front.h"

#include "app/dirs.h"
#include "core/alloc.h"

#include <stdio.h>
#include <string.h>

static const CoreJsonValue *get(const CoreJsonValue *o, const char *key)
{
    return o != NULL ? core_json_object_get(o, key) : NULL;
}

static const char *text(const CoreJsonValue *v)
{
    return v != NULL && v->type == CORE_JSON_STRING ? v->as.string.ptr : NULL;
}

static bool is_array(const CoreJsonValue *v)
{
    return v != NULL && v->type == CORE_JSON_ARRAY;
}

/* a choice's values: the description's [id, label] pairs, or the program's list by name with
 * the description's labels (each of its ids one, no other) */
static bool read_choices(EmuUi *ui, EmuSetting *s, const CoreJsonValue *values,
                         const CoreJsonValue *labels, const EmuValues *lists, int nlists,
                         CoreError *err)
{
    EmuChoice *c;
    int i, n = 0;
    if (is_array(values)) {
        n = (int)values->as.array.count;
        c = core_arena_alloc_zero_aligned(&ui->arena, sizeof *c * (size_t)(n ? n : 1),
                                          sizeof(void *));
        for (i = 0; i < n; i++) {
            const CoreJsonValue *pair = values->as.array.items[i];
            size_t k = is_array(pair) ? pair->as.array.count : 0;
            if ((k != 2 && k != 3) || (c[i].id = text(pair->as.array.items[0])) == NULL ||
                (c[i].label = text(pair->as.array.items[1])) == NULL ||
                (k == 3 && (c[i].system = text(pair->as.array.items[2])) == NULL)) {
                core_error_set(err, CORE_STATUS_PARSE_ERROR,
                               "%s: %s: a value is [ \"id\", \"label\" (, \"system\") ]",
                               ui->name, s->id);
                return false;
            }
        }
    } else {
        const EmuValues *list = NULL;
        for (i = 0; i < nlists && text(values) != NULL; i++) {
            list = strcmp(lists[i].name, text(values)) == 0 ? &lists[i] : list;
        }
        if (list == NULL || labels == NULL || labels->type != CORE_JSON_OBJECT) {
            core_error_set(err, CORE_STATUS_PARSE_ERROR,
                           "%s: %s: \"values\", pairs or a list of the program's with \"labels\"",
                           ui->name, s->id);
            return false;
        }
        while (list->id(n) != NULL) {
            n++;
        }
        c = core_arena_alloc_zero_aligned(&ui->arena, sizeof *c * (size_t)(n ? n : 1),
                                          sizeof(void *));
        if ((int)labels->as.object.count != n) {
            core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: %s: a label for each of %d values",
                           ui->name, s->id, n);
            return false;
        }
        for (i = 0; i < n; i++) {   /* in the labels' order: the menus' */
            int k = 0;
            const CoreJsonValue *label = labels->as.object.members[i].value;
            c[i].id = labels->as.object.members[i].key.ptr;
            if (is_array(label) && label->as.array.count == 2) {   /* [ label, system ] */
                c[i].system = text(label->as.array.items[1]);
                label = c[i].system != NULL ? label->as.array.items[0] : NULL;
            }
            c[i].label = text(label);
            while (k < n && strcmp(list->id(k), c[i].id) != 0) {
                k++;
            }
            if (k == n || c[i].label == NULL) {
                core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: %s: no value %s", ui->name,
                               s->id, c[i].id);
                return false;
            }
        }
    }
    s->choices = c;
    s->count = n;
    return true;
}

/* The settings of `doc` (the program's, or common.json's: the window's) after those read. */
static bool read_settings(EmuUi *ui, const CoreJsonValue *doc, const EmuValues *lists,
                          int nlists, CoreError *err)
{
    const CoreJsonValue *all = get(doc, "settings");
    size_t i;
    if (all == NULL) {
        return true;
    }
    if (!is_array(all) || ui->count + (int)all->as.array.count > EMU_SETTINGS_MAX) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: \"settings\": %d at most, in a list",
                       ui->name, EMU_SETTINGS_MAX);
        return false;
    }
    for (i = 0; i < all->as.array.count; i++) {
        const CoreJsonValue *v = all->as.array.items[i], *values = get(v, "values");
        const CoreJsonValue *restarts = get(v, "restarts");
        EmuSetting *s = &ui->settings[ui->count];
        const char *def = text(get(v, "default"));
        if ((s->id = text(get(v, "id"))) == NULL || (s->label = text(get(v, "label"))) == NULL ||
            strchr(s->id, '.') != NULL || emu_ui_setting(ui, s->id, strlen(s->id)) >= 0) {
            core_error_set(err, CORE_STATUS_PARSE_ERROR,
                           "%s: a setting has an \"id\" (no '.', none twice) and a \"label\"",
                           ui->name);
            return false;
        }
        s->restarts = restarts != NULL && restarts->type == CORE_JSON_BOOL && restarts->as.boolean;
        s->option = get(v, "option") == NULL || get(v, "option")->type != CORE_JSON_BOOL ||
                    get(v, "option")->as.boolean;
        s->ide = s->option && (get(v, "ide") == NULL || get(v, "ide")->type != CORE_JSON_BOOL ||
                               get(v, "ide")->as.boolean);
        s->help = text(get(v, "help"));
        s->systems = get(v, "systems");
        s->ide_default = get(v, "ideDefault");
        if (values != NULL &&
            !read_choices(ui, s, values, get(v, "labels"), lists, nlists, err)) {
            return false;
        }
        if (get(v, "default") != NULL && get(v, "default")->type == CORE_JSON_BOOL &&
            s->choices == NULL) {
            s->def = get(v, "default")->as.boolean;   /* a toggle on by default */
        } else if (def != NULL &&
                   (s->choices == NULL || (s->def = emu_setting_value_index(s, def)) < 0)) {
            core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: %s: no value %s", ui->name, s->id,
                           def);
            return false;
        }
        s->common = doc == ui->common;
        ui->values[ui->count] = s->def;
        ui->count++;
    }
    return true;
}

static const CoreJsonValue *parse(EmuUi *ui, const char *name, const char *text_,
                                  CoreError *err)
{
    CoreJsonParseOptions options = { true, true, 0 };
    CoreError why;
    const CoreJsonValue *v = core_json_parse(&ui->arena, text_, strlen(text_), &options, &why);
    if (v == NULL || v->type != CORE_JSON_OBJECT) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: %s", name,
                       v == NULL ? why.message : "not an object");
    }
    return v != NULL && v->type == CORE_JSON_OBJECT ? v : NULL;
}

bool emu_ui_parse(EmuUi *ui, const char *name, const char *own, const char *common,
                  const EmuValues *values, int nvalues, CoreError *err)
{
    memset(ui, 0, sizeof *ui);
    core_arena_init(&ui->arena, 0);
    snprintf(ui->name, sizeof ui->name, "%s", name);
    return (ui->own = parse(ui, name, own, err)) != NULL &&
           (ui->common = parse(ui, "common.json", common, err)) != NULL &&
           read_settings(ui, ui->own, values, nvalues, err) &&
           read_settings(ui, ui->common, values, nvalues, err);
}

bool emu_ui_load(EmuUi *ui, const char *program, const EmuValues *values, int nvalues,
                 CoreError *err)
{
    char path[96], *own = NULL, *common = NULL;
    size_t size;
    bool ok;
    snprintf(path, sizeof path, "emulators/%s.json", program);
    ok = app_dir_read(APP_DIR_DATA, path, &own, &size, err) == CORE_STATUS_OK &&
         app_dir_read(APP_DIR_DATA, "emulators/common.json", &common, &size, err) ==
             CORE_STATUS_OK;
    if (ok) {
        ok = emu_ui_parse(ui, path, own, common, values, nvalues, err);
    } else {
        memset(ui, 0, sizeof *ui);
        core_arena_init(&ui->arena, 0);
    }
    core_free(own);
    core_free(common);
    return ok;
}

void emu_ui_fini(EmuUi *ui)
{
    core_arena_fini(&ui->arena);
}

bool emu_ui_require(const EmuUi *ui, const char *const *ids, int count, CoreError *err)
{
    int i;
    for (i = 0; i < count; i++) {
        if (emu_ui_setting(ui, ids[i], strlen(ids[i])) < 0) {
            core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: no setting %s", ui->name, ids[i]);
            return false;
        }
    }
    for (i = 0; i < ui->count; i++) {
        count += ui->settings[i].common;   /* the window's */
    }
    if (ui->count != count) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: settings the program does not know",
                       ui->name);
        return false;
    }
    return true;
}

int emu_ui_setting(const EmuUi *ui, const char *id, size_t len)
{
    int i;
    for (i = 0; ui != NULL && i < ui->count; i++) {
        if (strlen(ui->settings[i].id) == len && strncmp(ui->settings[i].id, id, len) == 0) {
            return i;
        }
    }
    return -1;
}

int emu_ui_value(const EmuUi *ui, const char *id)
{
    int i = emu_ui_setting(ui, id, strlen(id));
    return i >= 0 ? ui->values[i] : ui->count == 0 ? 0 : -1;
}

const char *emu_ui_value_id(const EmuUi *ui, const char *id)
{
    int i = emu_ui_setting(ui, id, strlen(id));
    const EmuSetting *s = i >= 0 ? &ui->settings[i] : NULL;
    return s != NULL && s->choices != NULL && ui->values[i] >= 0 ? s->choices[ui->values[i]].id
                                                                  : NULL;
}

int emu_setting_value_index(const EmuSetting *setting, const char *value)
{
    int i;
    for (i = 0; i < setting->count; i++) {
        if (core_str_eq_nocase(core_str_from_cstr(setting->choices[i].id),
                               core_str_from_cstr(value))) {
            return i;
        }
    }
    return -1;
}

const CoreJsonValue *emu_ui_command(const EmuUi *ui, const char *id)
{
    const CoreJsonValue *v = get(get(ui->own, "commands"), id);
    return v != NULL ? v : get(get(ui->common, "commands"), id);
}

const CoreJsonValue *emu_ui_menus(const EmuUi *ui)
{
    return get(ui->own, "menus");
}

const CoreJsonValue *emu_ui_common_menu(const EmuUi *ui, const char *name)
{
    return get(get(ui->common, "menus"), name);
}

const CoreJsonValue *emu_ui_status(const EmuUi *ui)
{
    return get(ui->common, "status");
}

/* ---- --describe (D-135) ---- */

static void write_cstr(CoreJsonWriter *w, const char *key, const char *value)
{
    core_json_write_key(w, core_str_from_cstr(key));
    core_json_write_string(w, core_str_from_cstr(value));
}

void emu_ui_describe(const EmuUi *ui, const char *program, CoreStrBuf *out)
{
    CoreJsonWriter w;
    int i, k;
    core_json_writer_init(&w, out, 0);
    core_json_write_begin_object(&w);
    write_cstr(&w, "program", program);
    core_json_write_key(&w, CORE_STR_LIT("settings"));
    core_json_write_begin_array(&w);
    for (i = 0; i < ui->count; i++) {
        const EmuSetting *s = &ui->settings[i];
        core_json_write_begin_object(&w);
        write_cstr(&w, "id", s->id);
        write_cstr(&w, "label", s->label);
        write_cstr(&w, "help", s->help != NULL ? s->help : "");
        core_json_write_key(&w, CORE_STR_LIT("option"));
        core_json_write_bool(&w, s->option);
        core_json_write_key(&w, CORE_STR_LIT("ide"));
        core_json_write_bool(&w, s->ide);
        core_json_write_key(&w, CORE_STR_LIT("restarts"));
        core_json_write_bool(&w, s->restarts);
        if (s->systems != NULL) {
            core_json_write_key(&w, CORE_STR_LIT("systems"));
            core_json_write_value(&w, s->systems);
        }
        if (s->ide_default != NULL) {
            core_json_write_key(&w, CORE_STR_LIT("ideDefault"));
            core_json_write_value(&w, s->ide_default);
        }
        core_json_write_key(&w, CORE_STR_LIT("default"));
        if (s->choices == NULL) {
            core_json_write_bool(&w, s->def != 0);
        } else {
            core_json_write_string(&w, core_str_from_cstr(s->choices[s->def].id));
            core_json_write_key(&w, CORE_STR_LIT("values"));
            core_json_write_begin_array(&w);
            for (k = 0; k < s->count; k++) {
                core_json_write_begin_object(&w);
                write_cstr(&w, "id", s->choices[k].id);
                write_cstr(&w, "label", s->choices[k].label);
                if (s->choices[k].system != NULL) {
                    write_cstr(&w, "system", s->choices[k].system);
                }
                core_json_write_end_object(&w);
            }
            core_json_write_end_array(&w);
        }
        core_json_write_end_object(&w);
    }
    core_json_write_end_array(&w);
    core_json_write_end_object(&w);
}

bool emu_ui_describe_requested(const EmuUi *ui, const char *program, int argc, char **argv)
{
    CoreStrBuf out;
    if (argc != 2 || strcmp(argv[1], "--describe") != 0) {
        return false;
    }
    core_strbuf_init(&out);
    emu_ui_describe(ui, program, &out);
    core_strbuf_append_char(&out, '\n');
    fputs(core_strbuf_cstr(&out), stdout);
    fflush(stdout);
    core_strbuf_fini(&out);
    return true;
}
