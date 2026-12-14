#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "UI/Dialogs/PIDEditDialog.h"
#include "UI/Dialogs/DialogFrame.h"
#include "UI/Dialogs/EditControls.h" // drawEditChoiceButton -- dialog buttons, drawn and hit-tested together
#include "UI/TrainerViewScreen.h"
#include "UI/Common.h"
#include "UI/PKSEFramebuffer.h"
#include "Enums/GameVersion.h"
#include "Pokemon/PIDSearch.h" // encryptionConstantIsPID -- the dialog says when the two move together
#include "Pokemon/Pokemon.h"

namespace UI
{
    namespace Dialogs
    {
        void drawPIDEditDialog(UI::TrainerViewScreen &screen, UI::PKSEFramebuffer &framebuffer)
        {
            // The page's three-button shape again (B / Y / A), so it answers like the prompts
            // beside it. It stays up after each change and prints the value as it now stands, so
            // a reroll can be repeated, and B closes it with the new value kept.
            //
            // Nothing here refuses: legality is informational. What it does is say, before the
            // press, why THIS Pokemon may not take a new value cleanly -- an event Pokemon's values
            // are often fixed, Legends: Z-A derives them together, and a Gen 3-5 PID was generated
            // with its IVs -- because the legality report only says so after the fact.
            const Pokemon::Pokemon *pokemon = screen.detailsTargetPokemon();
            if (!pokemon)
            {
                return;
            }
            const bool editsPID = screen.details.pidEditTarget == TrainerViewScreen::PIDEditTarget::PID;
            const bool sharesValue = Pokemon::encryptionConstantIsPID(*pokemon);
            const bool formatHasEncryptionConstant = pokemon->hasEncryptionConstant();
            const int originGeneration = Enums::getVersionGeneration(pokemon->originGame());

            std::vector<std::string> notes;
            std::vector<std::string> warnings;
            if (sharesValue)
            {
                notes.push_back("3~5세대 출신이라 PID와 암호화 상수를 같은 값으로 함께 바꿉니다.");
            }
            if (editsPID || sharesValue)
            {
                if (!formatHasEncryptionConstant || sharesValue)
                {
                    notes.push_back("무작위: 이로치·성별·성격·특성을 그대로 두고 새 값을 고릅니다.");
                }
                else
                {
                    notes.push_back("무작위: 이로치 여부와 모양을 그대로 두고 새 값을 고릅니다.");
                }
                if (formatHasEncryptionConstant && !sharesValue)
                {
                    notes.push_back("직접 입력: 입력한 값에 따라 이로치 여부가 바뀔 수 있습니다.");
                }
                else
                {
                    notes.push_back("직접 입력: 입력한 값에 따라 이로치·성별·성격·특성이 바뀔 수 있습니다.");
                }
            }
            else
            {
                notes.push_back("무작위: 암호화 상수로 정해지는 진화·폼은 그대로 둡니다.");
                notes.push_back("직접 입력: 입력한 값에 따라 개무소 등의 진화가 바뀔 수 있습니다.");
            }
            if (pokemon->isFatefulEncounter())
            {
                warnings.push_back("배포 포켓몬은 값이 정해진 경우가 많아 바꾸면 부적법해질 수 있습니다.");
            }
            // Legends: Z-A is named on its own: PKHeX traces every one of its encounters back to the
            // seed that generated the PID, the encryption constant and the IVs together, and a
            // reroll keeps none of that link.
            if (pokemon->originGame() == static_cast<uint8_t>(Enums::GameVersion::ZA))
            {
                warnings.push_back("레전즈 Z-A 포켓몬은 값이 서로 이어져 있어 바꾸면 부적법해질 수 있습니다.");
            }
            if ((editsPID || sharesValue) && originGeneration >= 3 && originGeneration <= 5)
            {
                warnings.push_back("3~5세대 포켓몬은 PID가 개체값과 함께 정해져 바꾸면 부적법해질 수 있습니다.");
            }

            constexpr int dialogWidth = 740;
            constexpr int captionLineHeight = 28;
            const int lineCount = static_cast<int>(notes.size() + warnings.size());
            const int dialogHeight = 78 + 40 + lineCount * captionLineHeight + 18 + TouchTargetMin + 18;
            const int dialogX = (framebuffer.getWidth() - dialogWidth) / 2;
            const int dialogY = (framebuffer.getHeight() - dialogHeight) / 2;
            const std::string title = sharesValue ? "PID · 암호화 상수" : editsPID ? "PID" : "암호화 상수";
            const int contentY = drawDialogFrame(framebuffer, dialogX, dialogY, dialogWidth, dialogHeight, title, warnings.empty() ? Colors::Accent : Colors::Orange);

            char valueText[16];
            std::snprintf(valueText, sizeof(valueText), "%08X", static_cast<unsigned>(editsPID ? pokemon->pid() : pokemon->encryptionConstant()));
            framebuffer.drawText(dialogX + 28, contentY, "현재 값", Colors::TextDim);
            int valueWidth = 0, valueHeight = 0;
            framebuffer.measureText(valueText, valueWidth, valueHeight, TextStyle::Body);
            framebuffer.drawText(dialogX + dialogWidth - 28 - valueWidth, contentY, valueText, Colors::Accent);

            int lineY = contentY + 40;
            for (const std::string &note : notes)
            {
                framebuffer.drawText(dialogX + 28, lineY, note, Colors::TextDim, TextStyle::Caption);
                lineY += captionLineHeight;
            }
            for (const std::string &warning : warnings)
            {
                framebuffer.drawText(dialogX + 28, lineY, warning, Colors::Orange, TextStyle::Caption);
                lineY += captionLineHeight;
            }

            screen.touchButtons.clear();
            const int choiceButtonWidth = 176, buttonHeight = TouchTargetMin;
            const int buttonY = dialogY + dialogHeight - buttonHeight - 18;
            drawEditChoiceButton(screen, framebuffer, dialogX + 24, buttonY, choiceButtonWidth, buttonHeight, "B", "닫기", 0, Colors::PanelAlt);
            drawEditChoiceButton(screen, framebuffer, dialogX + (dialogWidth - choiceButtonWidth) / 2, buttonY, choiceButtonWidth, buttonHeight, "Y", "직접 입력", 2, Colors::PanelAlt);
            drawEditChoiceButton(screen, framebuffer, dialogX + dialogWidth - 24 - choiceButtonWidth, buttonY, choiceButtonWidth, buttonHeight, "A", "무작위", 1, Colors::PanelAlt);
        }
    }
}
