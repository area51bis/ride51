/*
 * emu/window/EmuWindowFail.cpp - A failure before the machine runs, in the program's window
 * (see emu_window.h).
 */
#include "emu/window/emu_window_fail.h"

#include "ui/UIApplication.h"
#include "ui/widgets/UIMessageBox.h"

#include <stdio.h>
#include <string.h>

namespace {

/* The program's window with nothing but the message box; it ends when the box closes. */
class FailWindow : public UIApplication {
public:
    FailWindow(const char *program, const EmuOptions *o, const char *message)
        : UIApplication(program, program), _message(message)
    {
        setIcon(program);
        keepSettingsFile();   /* the emulator's: its own members are not known here */
        if (o->style != NULL && strcmp(o->style, "modern") == 0) {
            setStyle(UI_STYLE_MODERN);
        }
    }

protected:
    virtual bool onStart(int argc, char **argv)
    {
        CORE_UNUSED(argc);
        CORE_UNUSED(argv);
        addTimer(0, false, UI_ACTION(FailWindow, tell));   /* once the window shows */
        return true;
    }

private:
    const char *_message;

    void tell()
    {
        messageBox(name(), _message, UI_MESSAGE_OK);
        quit(EMU_EXIT_FAILED);
    }
};

} /* namespace */

int emu_window_fail(const EmuOptions *common, const char *program, const char *message)
{
    fprintf(stderr, "%s: %s\n", program, message);
    if (emu_windowed(common)) {
        FailWindow window(program, common, message);
        window.run(0, NULL);
    }
    return EMU_EXIT_FAILED;
}
