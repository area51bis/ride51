/*
 * emu/window/EmuWindowScreen.cpp - EmuWindow's screen (see EmuWindow.h, D-135): how the GPU
 * draws the machine's picture, each system's settings, the monitor's type, the tube, the
 * shaders' parameters and View ▸ Monitor....
 */
#include "emu/window/EmuWindow.h"

#include "emu/window/EmuMonitorDialog.h"

#include "app/dirs.h"
#include "plat/display.h"
#include "core/alloc.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* The shader of the GPU's own (each pixel the nearest): no file. */
static const char BUILT_IN[] = "sharp";

/* The monitor's types (the setting "monitorType") of no "monitors" entry. */
static const char TYPE_DEFAULT[] = "default", TYPE_CUSTOM[] = "custom";

/* The tube's parameters (the window's, before any shader: plat_window_set_tube). */
static const char TUBE_PARAMS[] = "#pragma parameter persistence \"P&ersistence\" 0 0 0.95 0.05\n";
enum { PERSISTENCE };

/* A monochrome tube's phosphor (the setting "tube": P4, P1, P3); the others the pixels' own
 * colors. */
static const struct {
    const char *id;
    uint32_t    rgb;
} TINTS[] = {
    { "white", 0xFFFFFFu },
    { "green", 0x55FF55u },
    { "amber", 0xFFB000u },
};

/* The settings of EmuMonitorHost's choices. */
static const char *const CHOICE_SETTINGS[EmuMonitorHost::CHOICE_COUNT] = { "monitorType",
                                                                           "tube", "shader" };

int EmuWindow::commonIndex(const char *id) const
{
    return emu_ui_setting(_o->ui, id, strlen(id));
}

int EmuWindow::commonValue(const char *id) const
{
    return _o->ui->values[commonIndex(id)];
}

bool EmuWindow::hasGpu()
{
    return mainWindow() != NULL && plat_window_gpu(mainWindow());
}

EmuWindow::Signal EmuWindow::screenSignal()
{
    return SIGNAL_COMPOSITE;
}

int EmuWindow::screenLines()
{
    return _view->image().height;
}

/* What the CRT shader is told of the monitor now. */
void EmuWindow::showMonitor()
{
    if (mainWindow() != NULL) {
        plat_window_set_shader_value(mainWindow(), "u_signal", (float)screenSignal());
        plat_window_set_shader_value(mainWindow(), "u_lines", (float)CORE_MAX(screenLines(), 1));
        plat_window_set_shader_value(mainWindow(), "u_scale", (float)plat_display_scale());
    }
}

/* The shader's file (data/shaders/<id>.glsl) read, NULL for the GPU's own; false if it could
 * not be. */
bool EmuWindow::readShader(int shader, char **text, CoreError *err)
{
    const char *id = settingValueId(commonIndex("shader"), shader);
    char        path[64];
    size_t      size;
    *text = NULL;
    if (strcmp(id, BUILT_IN) == 0) {
        return true;
    }
    snprintf(path, sizeof path, "shaders/%s.glsl", id);
    return app_dir_read(APP_DIR_DATA, path, text, &size, err) == CORE_STATUS_OK;
}

void EmuWindow::applyScreen()
{
    PlatWindow *w = mainWindow();
    int         shader, k;
    if (w == NULL || !plat_window_gpu(w) || commonIndex("shader") < 0) {
        return;
    }
    shader = commonValue("shader");
    if (shader != _shader) {
        char     *text = NULL;
        CoreError err;
        bool      ok = readShader(shader, &text, &err) && plat_window_set_shader(w, text, &err);
        if (!ok) {
            fprintf(stderr, "%s: shader %s: %s\n", _program.cStr(),
                    settingValueId(commonIndex("shader"), shader), err.message);
        }
        _shader = ok ? shader : _shader;
        core_free(text);
    }
    for (k = 0; k < _shaders[shader].count; k++) {
        plat_window_set_shader_value(w, _shaders[shader].param[k].id,
                                     _screens[_screen].params[shader][k]);
    }
    showMonitor();
    applyTube();
}

/* The tube's color and persistence: the picture's, before the shader (which alone makes how
 * the monitor looks, at any color). */
void EmuWindow::applyTube()
{
    PlatWindow *w = mainWindow();
    int         tube = commonIndex("tube");
    uint32_t    tint = 0;
    size_t      i;
    if (w == NULL || !plat_window_gpu(w)) {
        return;
    }
    for (i = 0; tube >= 0 && i < CORE_ARRAY_COUNT(TINTS); i++) {
        if (strcmp(settingValueId(tube, commonValue("tube")), TINTS[i].id) == 0) {
            tint = TINTS[i].rgb;
        }
    }
    plat_window_set_tube(w, tint, _screens[_screen].params[TUBE][PERSISTENCE]);
    _view->invalidate();   /* drawn again */
}

/* Each shader's parameters (its file's: a file missing or wrong is the description's error),
 * then each system's settings at their defaults. */
void EmuWindow::initScreens()
{
    const EmuUi *ui = _o->ui;
    int          i, k, n, s;
    int          shaders = commonIndex("shader");
    for (s = 0; shaders >= 0 && s < ui->settings[shaders].count; s++) {
        char     *text = NULL, path[64];
        CoreError err;
        if (s == SHADERS_MAX) {
            uiError("too many values of", "shader");
            break;
        }
        snprintf(path, sizeof path, "shaders/%s.glsl", ui->settings[shaders].choices[s].id);
        if (!readShader(s, &text, &err) ||
            (text != NULL && !emu_shader_params(&_shaders[s], path, text, &err))) {
            uiError("a shader:", err.message);
        }
        core_free(text);
    }
    {
        CoreError err;
        if (!emu_shader_params(&_shaders[TUBE], "tube", TUBE_PARAMS, &err)) {
            uiError("the tube:", err.message);
        }
    }
    for (i = 0; i < ui->count && _systemSetting < 0; i++) {
        for (k = 0; !ui->settings[i].common && k < ui->settings[i].count; k++) {
            if (ui->settings[i].choices != NULL && ui->settings[i].choices[k].system != NULL) {
                _systemSetting = i;
                break;
            }
        }
    }
    _screenCount = 0;
    for (k = 0; k < (_systemSetting < 0 ? 1 : ui->settings[_systemSetting].count); k++) {
        const char *system = _systemSetting < 0 ? NULL
                                                : ui->settings[_systemSetting].choices[k].system;
        for (n = 0; n < _screenCount && !(system != NULL && _screens[n].system != NULL &&
                                          strcmp(system, _screens[n].system) == 0); n++) {
        }
        if (n == _screenCount && _screenCount < SCREENS_MAX && (system != NULL || k == 0)) {
            Screen *screen = &_screens[_screenCount++];
            screen->system = system;
            memcpy(screen->values, ui->values, sizeof ui->values);
            resetLook(screen);
            presetScreen(screen);
        }
    }
    takeScreen(screenNow());
}

void EmuWindow::resetLook(Screen *screen)
{
    int shaders = commonIndex("shader"), i, s;
    if (shaders >= 0 && !_o->ui->given[shaders]) {
        screen->values[shaders] = _o->ui->settings[shaders].def;
    }
    for (s = 0; s <= TUBE; s++) {
        for (i = 0; i < _shaders[s].count; i++) {
            screen->params[s][i] = _shaders[s].param[i].def;
        }
    }
}

void EmuWindow::presetScreen(Screen *screen)
{
    int                  monitor = commonIndex("monitorType");
    const char          *type = monitor >= 0 ? settingValueId(monitor, screen->values[monitor])
                                             : TYPE_CUSTOM;
    const CoreJsonValue *preset;
    if (strcmp(type, TYPE_CUSTOM) == 0) {
        return;
    }
    if (strcmp(type, TYPE_DEFAULT) == 0) {   /* the machine's own */
        preset = core_json_object_get(_o->ui->own, "screen");
        if (preset != NULL && screen->system != NULL) {
            preset = core_json_object_get(preset, screen->system);
        }
    } else {
        preset = core_json_object_get(core_json_object_get(_o->ui->common, "monitors"), type);
    }
    resetLook(screen);
    readScreen(preset, screen);
}

/* System n's settings the window's now. */
void EmuWindow::takeScreen(int n)
{
    int i;
    _screen = n;
    for (i = 0; i < _o->ui->count; i++) {
        if (_o->ui->settings[i].common) {
            _o->ui->values[i] = _screens[n].values[i];
        }
    }
}

int EmuWindow::screenNow()
{
    const char *system;
    int         n;
    if (_systemSetting < 0) {
        return 0;
    }
    system = _o->ui->settings[_systemSetting].choices[valueOf(_systemSetting)].system;
    for (n = 0; system != NULL && n < _screenCount; n++) {
        if (_screens[n].system != NULL && strcmp(_screens[n].system, system) == 0) {
            return n;
        }
    }
    return 0;
}

void EmuWindow::followSystem()
{
    int n = screenNow();
    if (n == _screen) {
        showMonitor();
        return;
    }
    takeScreen(n);
    applyScreen();
    if (_monitorDialog != NULL && _monitorDialog->shown()) {
        _monitorDialog->refresh();
    }
}

void EmuWindow::readSettings(const CoreJsonValue *doc)
{
    int n;
    readScreens(doc != NULL ? core_json_object_get(doc, "screen") : NULL);
    for (n = 0; n < _screenCount; n++) {
        presetScreen(&_screens[n]);   /* a type's as it is now */
    }
    _screen = -1;   /* taken again */
    followSystem();
}

/* "screen" (the settings file's, or the description's: the machine's own monitor): the window's
 * settings, by their ids and values' ids (a toggle's true or false), the tube's parameters
 * ("persistence": 0.6), and "parameters", each shader's ({ "crt": { "scanlines": 0.7 } }); of a
 * program of several systems, an object of each's ("gg": { ... }) */
void EmuWindow::readScreens(const CoreJsonValue *screen)
{
    int n;
    for (n = 0; screen != NULL && screen->type == CORE_JSON_OBJECT && n < _screenCount; n++) {
        readScreen(_screens[n].system != NULL ? core_json_object_get(screen, _screens[n].system)
                                              : screen,
                   &_screens[n]);
    }
}

void EmuWindow::readScreen(const CoreJsonValue *from, Screen *screen)
{
    const CoreJsonValue *params;
    int                  i, s;
    if (from == NULL || from->type != CORE_JSON_OBJECT) {
        return;
    }
    for (i = 0; i < _o->ui->count; i++) {
        const EmuSetting    *setting = &_o->ui->settings[i];
        const CoreJsonValue *v = core_json_object_get(from, setting->id);
        int                  value = -1;
        if (!setting->common || _o->ui->given[i] || v == NULL) {
            continue;
        }
        if (setting->choices == NULL && v->type == CORE_JSON_BOOL) {
            value = v->as.boolean;
        } else if (setting->choices != NULL && v->type == CORE_JSON_STRING) {
            value = emu_setting_value_index(setting, v->as.string.ptr);
        }
        screen->values[i] = value >= 0 ? value : screen->values[i];
    }
    readParams(from, TUBE, screen);
    params = core_json_object_get(from, "parameters");
    for (s = 0; params != NULL && params->type == CORE_JSON_OBJECT && s < SHADERS_MAX; s++) {
        readParams(_shaders[s].count > 0
                       ? core_json_object_get(params, settingValueId(commonIndex("shader"), s))
                       : NULL,
                   s, screen);
    }
}

/* Shader `shader`'s parameters, by their ids, from `from`. */
void EmuWindow::readParams(const CoreJsonValue *from, int shader, Screen *screen)
{
    int i;
    for (i = 0; from != NULL && from->type == CORE_JSON_OBJECT && i < _shaders[shader].count;
         i++) {
        const CoreJsonValue *v = core_json_object_get(from, _shaders[shader].param[i].id);
        if (v != NULL && v->type == CORE_JSON_NUMBER) {
            screen->params[shader][i] = emu_shader_param_fit(&_shaders[shader].param[i],
                                                             (float)v->as.number.value);
        }
    }
}

/* Shader `shader`'s parameters, by their ids, as keys of the object being written. */
void EmuWindow::writeParams(CoreJsonWriter *w, int shader, const Screen *screen)
{
    int i;
    for (i = 0; i < _shaders[shader].count; i++) {
        core_json_write_key(w, core_str_from_cstr(_shaders[shader].param[i].id));
        /* as the step gives it: 0.7, not 0.69999998 */
        core_json_write_number(w, floor((double)screen->params[shader][i] * 10000.0 + 0.5) /
                                      10000.0);
    }
}

void EmuWindow::writeSettings(CoreJsonWriter *w)
{
    int n;
    core_json_write_key(w, CORE_STR_LIT("screen"));
    if (_systemSetting < 0) {
        writeScreen(w, &_screens[0]);
        return;
    }
    core_json_write_begin_object(w);
    for (n = 0; n < _screenCount; n++) {
        core_json_write_key(w, core_str_from_cstr(_screens[n].system));
        writeScreen(w, &_screens[n]);
    }
    core_json_write_end_object(w);
}

void EmuWindow::writeScreen(CoreJsonWriter *w, const Screen *screen)
{
    int i, s;
    int shaders = commonIndex("shader");
    core_json_write_begin_object(w);
    for (i = 0; i < _o->ui->count; i++) {
        const EmuSetting *setting = &_o->ui->settings[i];
        if (!setting->common) {
            continue;
        }
        core_json_write_key(w, core_str_from_cstr(setting->id));
        if (setting->choices == NULL) {
            core_json_write_bool(w, screen->values[i] != 0);
        } else {
            core_json_write_string(w, core_str_from_cstr(setting->choices[screen->values[i]].id));
        }
    }
    if (shaders >= 0) {
        core_json_write_key(w, CORE_STR_LIT("parameters"));
        core_json_write_begin_object(w);
        for (s = 0; s < SHADERS_MAX && s < _o->ui->settings[shaders].count; s++) {
            if (_shaders[s].count == 0) {
                continue;
            }
            core_json_write_key(w, core_str_from_cstr(settingValueId(shaders, s)));
            core_json_write_begin_object(w);
            writeParams(w, s, screen);
            core_json_write_end_object(w);
        }
        core_json_write_end_object(w);
    }
    writeParams(w, TUBE, screen);
    core_json_write_end_object(w);
}

/* ---- View ▸ Monitor... ---------------------------------------------------------- */

void EmuWindow::editMonitor()
{
    if (_monitorDialog == NULL) {
        _monitorDialog = new EmuMonitorDialog(this);
    }
    _monitorDialog->refresh();
    _monitorDialog->show(_view);
}

void EmuWindow::closeMonitorDialog()
{
    if (_monitorDialog != NULL) {
        _monitorDialog->hide();
        delete _monitorDialog;
        _monitorDialog = NULL;
    }
}

int EmuWindow::choiceCount(int choice)
{
    int index = commonIndex(CHOICE_SETTINGS[choice]);
    return index < 0 ? 0
           : choice == CHOICE_SHADER ? CORE_MIN(_o->ui->settings[index].count, (int)SHADERS_MAX)
                                     : _o->ui->settings[index].count;
}

const char *EmuWindow::choiceLabel(int choice, int value)
{
    return _o->ui->settings[commonIndex(CHOICE_SETTINGS[choice])].choices[value].label;
}

int EmuWindow::choice(int choice)
{
    return commonIndex(CHOICE_SETTINGS[choice]) >= 0 ? commonValue(CHOICE_SETTINGS[choice]) : 0;
}

void EmuWindow::setChoice(int choice, int value)
{
    if (value != this->choice(choice)) {
        choose(commonIndex(CHOICE_SETTINGS[choice]), value);
    }
}

bool EmuWindow::custom()
{
    int monitor = commonIndex("monitorType");
    return monitor < 0 || strcmp(settingValueId(monitor, valueOf(monitor)), TYPE_CUSTOM) == 0;
}

const EmuShaderParams &EmuWindow::shaderParams(int shader)
{
    return _shaders[shader];
}

float EmuWindow::shaderParam(int shader, int param)
{
    return _screens[_screen].params[shader][param];
}

void EmuWindow::setShaderParam(int shader, int param, float value)
{
    const EmuShaderParam *p = &_shaders[shader].param[param];
    value = emu_shader_param_fit(p, value);
    _screens[_screen].params[shader][param] = value;
    if (shader == TUBE) {
        applyTube();
    } else if (shader == choice(CHOICE_SHADER) && hasGpu()) {
        plat_window_set_shader_value(mainWindow(), p->id, value);
        _view->invalidate();
    }
}
