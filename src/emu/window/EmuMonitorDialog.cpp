/*
 * emu/window/EmuMonitorDialog.cpp - View ▸ Monitor... (see EmuMonitorDialog.h).
 */
#include "emu/window/EmuMonitorDialog.h"

#include "core/str.h"
#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIComboBox.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UISlider.h"
#include "ui/widgets/UIStaticText.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const char DEFAULT_COMMAND[] = "monitor.default";

/* The choices' labels, in EmuMonitorHost::Choice's order. */
static const char *const CHOICE_LABELS[EmuMonitorHost::CHOICE_COUNT] = { "&Type:", "&Color:",
                                                                         "&Shader:" };

/* The decimals a parameter's step needs (0.05: 2). */
static int decimals(const EmuShaderParam *p)
{
    int d = 0;
    float scaled = p->step;
    while (d < 3 && fabsf(scaled - floorf(scaled + 0.5f)) > 1e-4f) {
        scaled *= 10.0f;
        d++;
    }
    return d;
}

/* A number's value as the dialog shows it, as wide as its widest. */
static void formatValue(const EmuShaderParam *p, float value, char *out, size_t size)
{
    char lo[32], hi[32];
    int d = decimals(p), width;
    snprintf(lo, sizeof lo, "%.*f", d, (double)p->min);
    snprintf(hi, sizeof hi, "%.*f", d, (double)p->max);
    width = (int)(strlen(lo) > strlen(hi) ? strlen(lo) : strlen(hi));
    snprintf(out, size, "%*.*f", width, d, (double)value);
}

EmuMonitorDialog::EmuMonitorDialog(EmuMonitorHost *host)
    : UIDialog("Monitor"), _host(host), _default(NULL), _count(0)
{
    UIGrid *form = new UIGrid();
    int s;
    memset(_rows, 0, sizeof _rows);
    memset(_choices, 0, sizeof _choices);
    memset(_choiceLabels, 0, sizeof _choiceLabels);
    _count = CORE_MIN(host->choiceCount(EmuMonitorHost::CHOICE_SHADER), (int)SHADERS_MAX);
    addChoice(form, EmuMonitorHost::CHOICE_TYPE, CHOICE_LABELS[EmuMonitorHost::CHOICE_TYPE]);
    addChoice(form, EmuMonitorHost::CHOICE_COLOR, CHOICE_LABELS[EmuMonitorHost::CHOICE_COLOR]);
    addParams(form, TUBE);
    addChoice(form, EmuMonitorHost::CHOICE_SHADER,
              CHOICE_LABELS[EmuMonitorHost::CHOICE_SHADER]);
    for (s = 0; s < _count; s++) {
        addParams(form, s);
    }
    add(form);
    _default = new UIButton("&Default", DEFAULT_COMMAND);
    addLeftButton(_default);
    addButton(new UIButton("Close", UI_COMMAND_CANCEL));
    for (s = 0; s < EmuMonitorHost::CHOICE_COUNT; s++) {
        if (_choices[s] != NULL) {
            setInitialFocus(_choices[s]);
            break;
        }
    }
    refresh();
}

/* A choice's row (as wide as a slider and its value), if the host has it. */
void EmuMonitorDialog::addChoice(UIGrid *form, int choice, const char *label)
{
    int n = _host->choiceCount(choice), i;
    if (n == 0) {
        return;
    }
    _choices[choice] = new UIComboBox();
    for (i = 0; i < n && (choice != EmuMonitorHost::CHOICE_SHADER || i < _count); i++) {
        UIHotkeyLabel text(_host->choiceLabel(choice, i));
        _choices[choice]->addItem(text.text().cStr());
    }
    _choiceLabels[choice] = new UILabel(label, _choices[choice]);
    form->add(_choiceLabels[choice], form->rowCount(), 0);
    form->add(_choices[choice], form->rowCount() - 1, 1, 1, 2);
}

/* Shader `shader`'s parameters' rows. */
void EmuMonitorDialog::addParams(UIGrid *form, int shader)
{
    const EmuShaderParams &ps = _host->shaderParams(shader);
    int k;
    for (k = 0; k < ps.count; k++) {
        const EmuShaderParam *p = &ps.param[k];
        Row *row = &_rows[shader][k];
        CoreStrBuf text;
        UIWidget *control;
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "%s:", p->label);
        if (p->names > 0) {
            row->choice = new UIComboBox();
            for (int i = 0; i < p->names; i++) {
                row->choice->addItem(p->name[i]);
            }
            control = row->choice;
        } else {
            row->slider = new UISlider();
            row->slider->setRange(0, emu_shader_param_steps(p));
            row->value = new UIStaticText("");
            control = row->slider;
        }
        row->label = new UILabel(core_strbuf_cstr(&text), control);
        form->addRow(row->label, control, row->value);
        core_strbuf_fini(&text);
    }
}

void EmuMonitorDialog::showParam(int shader, int param, bool shown, bool enabled)
{
    const EmuShaderParam *p = &_host->shaderParams(shader).param[param];
    const Row *row = &_rows[shader][param];
    UIWidget *control = row->slider != NULL ? (UIWidget *)row->slider : row->choice;
    float value = _host->shaderParam(shader, param);
    int index = (int)floorf((value - p->min) / p->step + 0.5f);
    char text[32];
    row->label->setVisible(shown);
    row->label->setEnabled(enabled);
    control->setVisible(shown);
    control->setEnabled(enabled);
    if (row->choice != NULL) {
        row->choice->setSelected(index);
        return;
    }
    row->value->setVisible(shown);
    row->value->setEnabled(enabled);
    row->slider->setValue(index);
    formatValue(p, value, text, sizeof text);
    row->value->setText(text);
}

void EmuMonitorDialog::refresh()
{
    bool custom = _host->custom();
    int now = _host->choice(EmuMonitorHost::CHOICE_SHADER), c, s, k;
    for (c = 0; c < EmuMonitorHost::CHOICE_COUNT; c++) {
        if (_choices[c] != NULL) {
            bool enabled = custom || c != EmuMonitorHost::CHOICE_SHADER;
            _choices[c]->setSelected(_host->choice(c));
            _choices[c]->setEnabled(enabled);
            _choiceLabels[c]->setEnabled(enabled);
        }
    }
    for (k = 0; k < _host->shaderParams(TUBE).count; k++) {
        showParam(TUBE, k, true, custom);
    }
    for (s = 0; s < _count; s++) {
        for (k = 0; k < _host->shaderParams(s).count; k++) {
            showParam(s, k, s == now, custom);
        }
    }
    _default->setEnabled(custom);
    fitToContent();
}

bool EmuMonitorDialog::paramChanged(UIWidget *source)
{
    int s, k;
    for (s = 0; s <= SHADERS_MAX; s++) {
        const EmuShaderParams &ps = _host->shaderParams(s);
        for (k = 0; (s < _count || s == TUBE) && k < ps.count; k++) {
            const Row *row = &_rows[s][k];
            const EmuShaderParam *p = &ps.param[k];
            if (source == row->slider || source == row->choice) {
                int index = row->slider != NULL ? row->slider->value() : row->choice->selected();
                _host->setShaderParam(s, k, p->min + (float)index * p->step);
                showParam(s, k, true, true);
                return true;
            }
        }
    }
    return false;
}

bool EmuMonitorDialog::onNotify(const UINotification &n)
{
    int c, k, s;
    for (c = 0; n.kind == UI_NOTIFY_CHANGED && c < EmuMonitorHost::CHOICE_COUNT; c++) {
        if (_choices[c] != NULL && n.source == _choices[c]) {
            _host->setChoice(c, _choices[c]->selected());
            refresh();
            return true;
        }
    }
    if (n.kind == UI_NOTIFY_CHANGED) {
        return paramChanged(n.source);
    }
    if (n.kind == UI_NOTIFY_COMMAND && n.command == UICommandId(DEFAULT_COMMAND)) {
        s = _host->choice(EmuMonitorHost::CHOICE_SHADER);
        for (k = 0; k < _host->shaderParams(TUBE).count; k++) {
            _host->setShaderParam(TUBE, k, _host->shaderParams(TUBE).param[k].def);
        }
        for (k = 0; s >= 0 && s < _count && k < _host->shaderParams(s).count; k++) {
            _host->setShaderParam(s, k, _host->shaderParams(s).param[k].def);
        }
        refresh();
        return true;
    }
    return UIDialog::onNotify(n);
}
