#ifndef UI_DIALOGS_PIDEDITDIALOG_H
#define UI_DIALOGS_PIDEDITDIALOG_H

namespace UI
{
    class PKSEFramebuffer;
    class TrainerViewScreen;
}

namespace UI
{
    namespace Dialogs
    {
        // The details editor's PID editor, opened by A on the PID or the encryption constant row:
        // the value, what a reroll keeps, why this Pokemon may not take a new value cleanly, and
        // its three buttons -- B (touch id 0) closes, A (1) rerolls, Y (2) types a value.
        void drawPIDEditDialog(UI::TrainerViewScreen &screen, UI::PKSEFramebuffer &framebuffer);
    }
}

#endif
