/*
 * emu/front/emu_options.c - The options every emulator program takes (see
 * emu_front.h).
 */
#include "emu/front/emu_front.h"

#include "core/str.h"

#include <stdlib.h>
#include <string.h>

static bool opt_headless(void *o, const char *v)
{
    CORE_UNUSED(v);
    ((EmuOptions *)o)->headless = true;
    return true;
}

static bool opt_unlimited(void *o, const char *v)
{
    CORE_UNUSED(v);
    ((EmuOptions *)o)->unlimited = true;
    return true;
}

static bool opt_mute(void *o, const char *v)
{
    CORE_UNUSED(v);
    ((EmuOptions *)o)->mute = true;
    return true;
}

static bool opt_timeout(void *o, const char *v)
{
    ((EmuOptions *)o)->timeout = atof(v);
    return ((EmuOptions *)o)->timeout > 0;
}

static bool opt_style(void *o, const char *v)
{
    ((EmuOptions *)o)->style = v;
    return strcmp(v, "retro") == 0 || strcmp(v, "modern") == 0;
}

static bool opt_input(void *o, const char *v)
{
    ((EmuOptions *)o)->input = v;
    return true;
}

static bool opt_port(void *o, const char *v)
{
    int port = atoi(v);
    ((EmuOptions *)o)->debug_port = port;
    return port >= 0 && port <= 0xFFFF;
}

static bool opt_token(void *o, const char *v)
{
    ((EmuOptions *)o)->debug_token = v;
    return true;
}

static bool opt_screenshot(void *o, const char *v)
{
    ((EmuOptions *)o)->screenshot = v;
    return true;
}

static bool opt_screenshot_at(void *o, const char *v)
{
    ((EmuOptions *)o)->screenshot_at = atof(v);
    return ((EmuOptions *)o)->screenshot_at > 0;
}

bool emu_parse_address_to(const char *v, long top, long *address)
{
    char *end;
    *address = strtol(v, &end, 16);
    return *v != '\0' && (*end == '\0' || ((*end == 'h' || *end == 'H') && end[1] == '\0')) &&
           *address >= 0 && *address <= top;
}

bool emu_parse_address(const char *v, long *address)
{
    return emu_parse_address_to(v, 0xFFFF, address);
}

static bool opt_screen(void *o, const char *v)
{
    ((EmuOptions *)o)->screen = v;
    return true;
}

static const EmuOption COMMON[] = {
    { "--headless", false, opt_headless },     { "--unlimited", false, opt_unlimited },
    { "--mute", false, opt_mute },             { "--timeout", true, opt_timeout },
    { "--style", true, opt_style },            { "--input", true, opt_input },
    { "--debug-port", true, opt_port },        { "--debug-token", true, opt_token },
    { "--screenshot", true, opt_screenshot },  { "--screenshot-at", true, opt_screenshot_at },
    { "--screen", true, opt_screen },
};

void emu_options_init(EmuOptions *o)
{
    memset(o, 0, sizeof *o);
    o->timeout = 60;
    o->debug_port = -1;
    o->screenshot_at = 2.0;
}

static const EmuOption *find(const EmuOption *table, size_t count, const char *name)
{
    size_t i;
    for (i = 0; i < count; i++) {
        if (strcmp(table[i].name, name) == 0) {
            return &table[i];
        }
    }
    return NULL;
}

/* --id (a toggle on) or --id VALUE of a setting at argv[*i]: 1 read, 0 not a setting's, -1
 * wrong */
static int parse_setting(EmuUi *ui, int argc, char **argv, int *i)
{
    const char *name = argv[*i];
    bool off = strncmp(name, "--no-", 5) == 0;   /* a toggle off: --no-ID */
    int k = ui != NULL && name[1] == '-'
                ? emu_ui_setting(ui, name + (off ? 5 : 2), strlen(name + (off ? 5 : 2)))
                : -1;
    if (k < 0 || !ui->settings[k].option || (off && ui->settings[k].choices != NULL)) {
        return 0;
    }
    ui->given[k] = true;
    if (ui->settings[k].choices == NULL) {
        ui->values[k] = !off;
        return 1;
    }
    if (*i + 1 >= argc ||
        (ui->values[k] = emu_setting_value_index(&ui->settings[k], argv[++*i])) < 0) {
        return -1;
    }
    return 1;
}

int emu_options_parse(int argc, char **argv, EmuOptions *common, const EmuOption *own,
                      size_t own_count, void *own_options)
{
    int i;
    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        int setting = parse_setting(common->ui, argc, argv, &i);
        if (setting != 0) {
            if (setting < 0) {
                return -1;
            }
            continue;
        }
        const EmuOption *opt = find(own, own_count, argv[i]);
        void *target = own_options;
        if (opt == NULL) {
            opt = find(COMMON, CORE_ARRAY_COUNT(COMMON), argv[i]);
            target = common;
        }
        if (opt == NULL || (opt->value && i + 1 >= argc) ||
            !opt->set(target, opt->value ? argv[++i] : NULL)) {
            return -1;
        }
    }
    return i;
}

char *emu_input_unescape(const char *text)
{
    char *out = core_str_dup(text != NULL ? text : "");
    size_t i, n = 0;
    for (i = 0; out[i] != '\0'; i++) {
        if (out[i] == '\\' && out[i + 1] == 'n') {
            out[n++] = '\r';
            i++;
        } else {
            out[n++] = out[i];
        }
    }
    out[n] = '\0';
    return out;
}
