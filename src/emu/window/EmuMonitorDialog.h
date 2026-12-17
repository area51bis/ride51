/*
 * emu/window/EmuMonitorDialog.h - View ▸ Monitor... (D-135): how the machine's picture is
 * shown where the GPU draws the window, modeless (UIDialog::show), each change seen at once.
 *
 * Type: (the window's setting "monitorType": Default, the machine's own; CRT; LCD (TFT); LCD
 * (STN); Custom) and below it Color: (the setting "tube": the pixels' own colors, or a
 * monochrome tube's), always enabled; then the tube's parameters (Persistence), Shader: (the
 * setting "shader") and the shown shader's parameters as its file declares them
 * (emu_shader.h): a number a slider with its value beside it, a choice a drop-down list. A
 * type sets those (its values shown, disabled); Custom lets them be changed, and Default puts
 * the tube's and the shown shader's back to their defaults. A setting the window lacks has
 * no row. Close, Esc or the close button take the dialog away. What it shows is the host's
 * (EmuWindow's: the machine's system's settings); refresh() reads it again (another system).
 *
 * Ownership: the host is the caller's and outlives the dialog. Thread-safety: UI thread only.
 */
#ifndef EMU_WINDOW_EMU_MONITOR_DIALOG_H
#define EMU_WINDOW_EMU_MONITOR_DIALOG_H

#include "emu/front/emu_shader.h"
#include "ui/widgets/UIDialog.h"

class UIButton;
class UIComboBox;
class UILabel;
class UISlider;
class UIStaticText;

/* What the dialog shows and changes: the choices (a setting's values each: the type, the
 * color, the shader), whether the rest is the user's (Custom), and the parameters, each
 * shader's and the tube's (shader TUBE). */
class EmuMonitorHost {
public:
    enum Choice { CHOICE_TYPE, CHOICE_COLOR, CHOICE_SHADER, CHOICE_COUNT };
    enum { SHADERS_MAX = 8, TUBE = SHADERS_MAX };

    virtual ~EmuMonitorHost() {}
    virtual int         choiceCount(int choice) = 0;   /* 0: none (no row) */
    virtual const char *choiceLabel(int choice, int value) = 0;   /* with its mnemonic */
    virtual int         choice(int choice) = 0;
    virtual void        setChoice(int choice, int value) = 0;
    virtual bool        custom() = 0;
    virtual const EmuShaderParams &shaderParams(int shader) = 0;
    virtual float                  shaderParam(int shader, int param) = 0;
    /* `value` fitted to the parameter (emu_shader_param_fit). */
    virtual void                   setShaderParam(int shader, int param, float value) = 0;
};

class EmuMonitorDialog : public UIDialog {
public:
    enum { SHADERS_MAX = EmuMonitorHost::SHADERS_MAX, TUBE = EmuMonitorHost::TUBE };

    explicit EmuMonitorDialog(EmuMonitorHost *host);

    /* What the host has now. */
    void refresh();

    /* The controls (tests): a choice's list (NULL: none); parameter `param` of shader
     * `shader` (TUBE: the tube's; a number's slider, or a choice's list) and its value's
     * text; Default. */
    UIComboBox   *choiceList(int choice) const { return _choices[choice]; }
    UISlider     *slider(int shader, int param) const { return _rows[shader][param].slider; }
    UIComboBox   *choice(int shader, int param) const { return _rows[shader][param].choice; }
    UIStaticText *valueText(int shader, int param) const { return _rows[shader][param].value; }
    UIButton     *defaultButton() const { return _default; }

    virtual bool onNotify(const UINotification &n);

private:
    struct Row {
        UILabel      *label;
        UISlider     *slider;
        UIComboBox   *choice;
        UIStaticText *value;
    };

    EmuMonitorHost *_host;
    UIComboBox     *_choices[EmuMonitorHost::CHOICE_COUNT];
    UILabel        *_choiceLabels[EmuMonitorHost::CHOICE_COUNT];
    UIButton       *_default;
    Row             _rows[SHADERS_MAX + 1][EMU_SHADER_PARAMS_MAX];
    int             _count;   /* the shaders */

    void addChoice(class UIGrid *form, int choice, const char *label);
    void addParams(class UIGrid *form, int shader);
    /* Parameter `param` of shader `shader` as the host has it, shown and enabled or not. */
    void showParam(int shader, int param, bool shown, bool enabled);
    /* The control that changed: its parameter given to the host. */
    bool paramChanged(UIWidget *source);
};

#endif /* EMU_WINDOW_EMU_MONITOR_DIALOG_H */
