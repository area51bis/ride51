#include "ide/debug/IDEDebugPanel.h"

#include "ui/widgets/UISections.h"

/* The sections' shares of the width (in proportion: any unit). */
enum { CALL_STACK_SHARE = 30, VARIABLES_SHARE = 40, WATCHES_SHARE = 30 };

IDEDebugPanel::IDEDebugPanel()
    : UIDockPanel("debug", "&Debug", UI_DOCK_BOTTOM), _sections(new UISections()),
      _callStack(new IDECallStackPanel()), _variables(new IDEVariablesPanel()),
      _watches(new IDEWatchesPanel())
{
    _sections->addSection("Call Stack", _callStack, CALL_STACK_SHARE);
    _sections->addSection("Variables", _variables, VARIABLES_SHARE);
    _sections->addSection("Watches", _watches, WATCHES_SHARE);
    setContent(_sections);
}
