/*
 * z51/z51_options.c - The compiler's options as a command line writes them
 * (-O, -D, -I, --org, --machine, --code, --mapper, --pointers): one reading for z51c's
 * command line and the IDE's analysis, which gives the arguments its builds give z51.
 */
#include "z51/z51.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef bool (*OptionFn)(Z51Options *o, const char *value);

static bool opt_machine(Z51Options *o, const char *v)
{
    return z51_machine_named(v, &o->machine);
}

static bool opt_optimize(Z51Options *o, const char *v)
{
    static const char *const NAMES[] = { "balanced", "speed", "size" };
    for (int i = 0; i < 3; i++) {
        if (!strcmp(v, NAMES[i])) {
            o->optimize = (Z51Optimize)i;
            return true;
        }
    }
    return false;
}

static bool opt_define(Z51Options *o, const char *v)
{
    if (o->ndefines == Z51_MAX_OPTION_LIST || !*v || *v == '=') {
        return false;
    }
    o->defines[o->ndefines++] = v;
    return true;
}

static bool opt_include(Z51Options *o, const char *v)
{
    if (o->nincludes == Z51_MAX_OPTION_LIST || !*v) {
        return false;
    }
    o->includes[o->nincludes++] = v;
    return true;
}

static bool opt_org(Z51Options *o, const char *v)
{
    char *end;
    long  n = strtol(v, &end, 0);
    if (!*v || *end || n < 0 || n > 0xFFFF) {
        return false;
    }
    o->org = (int)n;
    return true;
}

static bool opt_mapper(Z51Options *o, const char *v)
{
    Z51Mapper m;
    if (!z51_mapper_named(v, &m)) {
        return false;
    }
    o->mapper = (int)m;
    return true;
}

static bool opt_pointers(Z51Options *o, const char *v)
{
    o->far_pointers = !strcmp(v, "far");
    return o->far_pointers || !strcmp(v, "near");
}

static bool opt_code(Z51Options *o, const char *v)
{
    o->code = !strcmp(v, "rom") ? 1 : !strcmp(v, "ram") ? 0 : -2;
    return o->code >= 0;
}

/* an option: its name and what reads its value (the next word, or glued to a one-letter name:
 * -DNAME, -Ospeed) */
static const struct {
    const char *name;
    OptionFn    fn;
} OPTIONS[] = {
    { "--machine", opt_machine }, { "-O", opt_optimize }, { "-D", opt_define },
    { "-I", opt_include },        { "--org", opt_org },         { "--code", opt_code },
    { "--mapper", opt_mapper },   { "--pointers", opt_pointers },
};

void z51_options_init(Z51Options *o)
{
    memset(o, 0, sizeof *o);
    o->machine = Z51_ZX48;
    o->optimize = Z51_OPTIMIZE_BALANCED;
    o->org = -1;
    o->code = -1;
    o->mapper = -1;
}

int z51_options_parse(Z51Options *o, int argc, const char *const *argv, int i, char *err,
                      size_t cap)
{
    const char *a = argv[i];
    for (size_t k = 0; k < sizeof OPTIONS / sizeof OPTIONS[0]; k++) {
        size_t      n = strlen(OPTIONS[k].name);
        const char *value;
        int         took = 1;
        if (!strcmp(a, OPTIONS[k].name)) {
            if (i + 1 >= argc) {
                snprintf(err, cap, "%s needs a value", a);
                return -1;
            }
            value = argv[i + 1];
            took = 2;
        } else if (n == 2 && !strncmp(a, OPTIONS[k].name, 2)) {
            value = a + 2;
        } else {
            continue;
        }
        if (!OPTIONS[k].fn(o, value)) {
            snprintf(err, cap, "%s %s: not a value it takes", OPTIONS[k].name, value);
            return -1;
        }
        return took;
    }
    return 0;
}

void z51_options_apply(Z51 *r, const Z51Options *o)
{
    z51_set_machine(r, o->machine);
    if (o->mapper >= 0) {
        z51_set_mapper(r, (Z51Mapper)o->mapper);
    }
    if (o->far_pointers) {
        z51_set_far_pointers(r, true);
    }
    z51_set_optimize(r, o->optimize);
    if (o->code >= 0) {
        z51_set_code(r, o->code == 1);
    }
    if (o->org >= 0) {
        z51_set_org(r, (uint16_t)o->org);
    }
    for (int i = 0; i < o->nincludes; i++) {
        z51_add_path(r, o->includes[i]);
    }
    for (int i = 0; i < o->ndefines; i++) {
        char        name[128];
        const char *eq = strchr(o->defines[i], '=');
        size_t      n = eq ? (size_t)(eq - o->defines[i]) : strlen(o->defines[i]);
        snprintf(name, sizeof name, "%.*s", (int)n, o->defines[i]);
        z51_define(r, name, eq != NULL, eq ? z51_define_value(eq + 1) : 0);
    }
}
