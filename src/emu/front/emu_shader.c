/*
 * emu/front/emu_shader.c - A shader's parameters (see emu_shader.h).
 */
#include "emu/front/emu_shader.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char PRAGMA[] = "#pragma parameter";

static const char *skip_blanks(const char *p)
{
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    return p;
}

/* A quoted string at *p into `out` (no quotes inside); false if none or too long. */
static bool quoted(const char **p, char *out, size_t size)
{
    const char *s = skip_blanks(*p), *end;
    if (*s != '"' || (end = strchr(s + 1, '"')) == NULL ||
        memchr(s + 1, '\n', (size_t)(end - s - 1)) != NULL || (size_t)(end - s - 1) >= size) {
        return false;
    }
    memcpy(out, s + 1, (size_t)(end - s - 1));
    out[end - s - 1] = '\0';
    *p = end + 1;
    return true;
}

static bool number(const char **p, float *out)
{
    char *end;
    const char *s = skip_blanks(*p);
    double v = strtod(s, &end);
    if (end == s) {
        return false;
    }
    *out = (float)v;
    *p = end;
    return true;
}

static bool identifier(const char **p, char *out, size_t size)
{
    const char *s = skip_blanks(*p), *e = s;
    while ((*e >= 'a' && *e <= 'z') || (*e >= 'A' && *e <= 'Z') || *e == '_' ||
           (e > s && *e >= '0' && *e <= '9')) {
        e++;
    }
    if (e == s || (size_t)(e - s) >= size) {
        return false;
    }
    memcpy(out, s, (size_t)(e - s));
    out[e - s] = '\0';
    *p = e;
    return true;
}

int emu_shader_param_steps(const EmuShaderParam *p)
{
    return (int)floorf((p->max - p->min) / p->step + 0.5f);
}

/* One line's parameter after the pragma; false if wrong. */
static bool read_param(const char *p, EmuShaderParam *out)
{
    memset(out, 0, sizeof *out);
    if (!identifier(&p, out->id, sizeof out->id) || !quoted(&p, out->label, sizeof out->label) ||
        !number(&p, &out->def) || !number(&p, &out->min) || !number(&p, &out->max) ||
        !number(&p, &out->step) || out->step <= 0.0f || out->min > out->max ||
        out->def < out->min || out->def > out->max) {
        return false;
    }
    while (out->names < EMU_SHADER_NAMES_MAX &&
           quoted(&p, out->name[out->names], sizeof out->name[0])) {
        out->names++;
    }
    p = skip_blanks(p);
    return (*p == '\0' || *p == '\n' || *p == '\r') &&
           (out->names == 0 || out->names == emu_shader_param_steps(out) + 1);
}

bool emu_shader_params(EmuShaderParams *out, const char *name, const char *text,
                       CoreError *err)
{
    const char *line = text;
    int n = 1;
    memset(out, 0, sizeof *out);
    for (; line != NULL && *line != '\0'; n++) {
        const char *p = skip_blanks(line), *next = strchr(line, '\n');
        if (strncmp(p, PRAGMA, sizeof PRAGMA - 1) == 0) {
            EmuShaderParam param;
            if (!read_param(p + sizeof PRAGMA - 1, &param) ||
                emu_shader_param_index(out, param.id) >= 0 ||
                out->count == EMU_SHADER_PARAMS_MAX) {
                core_error_set(err, CORE_STATUS_PARSE_ERROR,
                               "%s:%d: a parameter: ID \"Label\" DEFAULT MINIMUM MAXIMUM STEP "
                               "[\"Name\" a value...], none twice, %d at most",
                               name, n, EMU_SHADER_PARAMS_MAX);
                return false;
            }
            out->param[out->count++] = param;
        }
        line = next != NULL ? next + 1 : NULL;
    }
    return true;
}

float emu_shader_param_fit(const EmuShaderParam *p, float value)
{
    float steps = floorf((value - p->min) / p->step + 0.5f);
    float v = p->min + steps * p->step;
    return v < p->min ? p->min : v > p->max ? p->max : v;
}

int emu_shader_param_index(const EmuShaderParams *params, const char *id)
{
    int i;
    for (i = 0; i < params->count; i++) {
        if (strcmp(params->param[i].id, id) == 0) {
            return i;
        }
    }
    return -1;
}
