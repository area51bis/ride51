#include "ui/dock/UIDockNameDialog.h"

enum { NAME_CHARS = 32, NAME_MAX = 64 };

UIDockNameDialog::UIDockNameDialog() : UIInputDialog("Save layout", "&Name:", "", NAME_CHARS,
                                                     NAME_MAX)
{
}

bool UIDockNameDialog::accept(const char *text)
{
    return text[0] != '\0';
}
