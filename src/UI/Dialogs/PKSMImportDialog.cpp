#include "UI/Dialogs/PKSMImportDialog.h"

#include <algorithm>
#include <string>
#include <vector>

#include "UI/TrainerViewScreen.h"
#include "UI/Common.h"
#include "UI/PKSEFramebuffer.h"
#include "UI/Dialogs/EditControls.h" // drawEditChoiceButton -- dialog buttons, drawn and hit-tested together
#include "UI/ScreenChrome.h"
#include "UI/Dialogs/DialogFrame.h"
#include "Trainer/Bank.h"

namespace UI
{
    namespace Dialogs
    {

        namespace
        {
            constexpr int BUTTON_HEIGHT = TouchTargetMin;

            /// One "label ............ value" row; the value is right-aligned so a column of numbers lines up.
            int statRow(PKSEFramebuffer &framebuffer, int rowX, int rowY, int rowWidth, const std::string &label, const std::string &value, Color labelCol, Color valueCol)
            {
                int labelWidth, lh;
                framebuffer.measureText(label, labelWidth, lh, TextStyle::Body);
                int valueWidth, vh;
                framebuffer.measureText(value, valueWidth, vh, TextStyle::Body);
                framebuffer.drawText(rowX, rowY, label, labelCol, TextStyle::Body);
                framebuffer.drawText(rowX + rowWidth - valueWidth, rowY, value, valueCol, TextStyle::Body);
                return std::max(lh, vh) + 8;
            }

            /// The per-generation table. Returns the height it used.
            int drawGenTable(PKSEFramebuffer &framebuffer, int genTableX, int genTableY, int genTableWidth, const Trainer::PKSMImportReport &report)
            {
                int used = 0;
                for (int pKSM_GENIndex = 0; pKSM_GENIndex < Trainer::PKSM_GEN_COUNT; ++pKSM_GENIndex)
                {
                    if (report.perGen[pKSM_GENIndex] == 0)
                        continue;
                    const bool isImportable = Trainer::pksmGenImportable(static_cast<uint32_t>(pKSM_GENIndex));
                    const std::string label = std::string("   ") + Trainer::pksmGenName(static_cast<uint32_t>(pKSM_GENIndex));
                    const std::string value = std::to_string(report.perGen[pKSM_GENIndex]) + (isImportable ? "   가져옴" : "   PKSE 형식 없음");
                    used += statRow(framebuffer, genTableX, genTableY + used, genTableWidth, label, value, isImportable ? Colors::Text : Colors::TextDim, isImportable ? Colors::Text : Colors::TextDim);
                }
                return used;
            }

            int genTableRows(const Trainer::PKSMImportReport &report)
            {
                int count = 0;
                for (int pKSM_GENIndex = 0; pKSM_GENIndex < Trainer::PKSM_GEN_COUNT; ++pKSM_GENIndex)
                    if (report.perGen[pKSM_GENIndex])
                        ++count;
                return count;
            }

            /// Y for a centred card that must still clear the nav bar. Both of these dialogs size
            /// themselves from their content -- a bank holding all nine generations makes the preview
            /// tall enough to run under the footer if it is simply centred.
            int cardTop(PKSEFramebuffer &framebuffer, int cardHeight)
            {
                const int lowest = framebuffer.getHeight() - NAV_BAR_HEIGHT - cardHeight - 8;
                return std::max(8, std::min((framebuffer.getHeight() - cardHeight) / 2, lowest));
            }
        }

        void drawPKSMImportPreview(TrainerViewScreen &screen, PKSEFramebuffer &framebuffer)
        {
            const auto &r = screen.pksmImport.importer.report();

            // Sized to the content: the generation table is however many generations the file holds, and
            // the notes below it appear only when they have something to say.
            const int genRows = genTableRows(r);
            const bool noteSkip = (r.unsupported > 0);
            const bool noteDamage = (r.damaged > 0);
            const bool noteG3 = (r.gen3NonFRLG > 0);
            const bool noteTight = (r.sourceBoxesUsed > screen.emptyBankBoxCount());
            const int noteLines = (noteTight ? 1 : 0) + (noteSkip ? 1 : 0) + (noteDamage ? 1 : 0) + (noteG3 ? 2 : 0);

            const int cardWidth = 900;
            const int cardHeight = 78 + 34 + 26 + genRows * 30 + 22 + 30 + noteLines * 24 + 26 + BUTTON_HEIGHT + 20;
            const int cardX = (framebuffer.getWidth() - cardWidth) / 2;
            const int cardY = cardTop(framebuffer, cardHeight);

            int centerY = drawDialogFrame(framebuffer, cardX, cardY, cardWidth, cardHeight, "PKSM 뱅크에서 가져오기", Colors::Text);
            const int centerX = cardX + 28, cw = cardWidth - 56;

            framebuffer.drawText(centerX, centerY, screen.pksmImport.fileName, Colors::Accent, TextStyle::Body);
            centerY += 34;

            framebuffer.drawText(centerX, centerY, "PKSM 뱅크 v" + std::to_string(r.containerVersion) + "  -  박스 " + std::to_string(r.sourceBoxes) + "개, 포켓몬 " + std::to_string(r.occupied) + "마리 보관", Colors::TextDim, TextStyle::Caption);
            centerY += 26;

            centerY += drawGenTable(framebuffer, centerX, centerY, cw, r);
            centerY += 10;
            framebuffer.drawHDivider(centerX, centerY, cw);
            centerY += 12;

            // The headline: how many arrive, and into how many boxes. Each PKSM box that holds anything
            // is copied whole into an empty bank box, so the box count is what decides whether it fits --
            // not the Pokemon count.
            framebuffer.drawText(centerX, centerY, "포켓몬 " + std::to_string(r.importable) + "마리를 추가해 빈 뱅크 박스 " + std::to_string(r.sourceBoxesUsed) + "개를 채웁니다.", Colors::Text, TextStyle::Body);
            centerY += 30;

            if (r.sourceBoxesUsed > screen.emptyBankBoxCount())
            {
                framebuffer.drawText(centerX, centerY, "빈 뱅크 박스가 " + std::to_string(screen.emptyBankBoxCount()) + "개뿐이라 나머지는 아무 빈 슬롯에나 들어갑니다.", Colors::Warning, TextStyle::Caption);
                centerY += 24;
            }

            if (noteSkip)
            {
                framebuffer.drawText(centerX, centerY, std::to_string(r.unsupported) + "마리는 건너뜁니다 - PKSE에 해당 세대 형식이 없습니다.", Colors::Warning, TextStyle::Caption);
                centerY += 24;
            }
            if (noteDamage)
            {
                framebuffer.drawText(centerX, centerY, "기록 " + std::to_string(r.damaged) + "개는 읽을 수 없어 건너뜁니다.", Colors::Warning, TextStyle::Caption);
                centerY += 24;
            }
            if (noteG3)
            {
                framebuffer.drawText(centerX, centerY, "3세대 기록 " + std::to_string(r.gen3NonFRLG) + "개의 출신이 파이어레드·리프그린이 아닙니다.", Colors::TextDim, TextStyle::Caption);
                centerY += 24;
                framebuffer.drawText(centerX, centerY, "정상적으로 가져와지고 동작하지만, PKSE에 해당 인카운터 데이터가 없습니다.", Colors::TextDim, TextStyle::Caption);
                centerY += 24;
            }

            centerY += 4;
            framebuffer.drawText(centerX, centerY, "보관함을 나갈 때 저장을 선택하기 전까지는 아무것도 기록되지 않습니다.", Colors::TextDim, TextStyle::Caption);

            // Buttons. Ids match the storage dialogs' convention: 0 = cancel, 1 = confirm.
            const int buttonY = cardY + cardHeight - BUTTON_HEIGHT - 16, bw = (cw - 16) / 2;
            screen.touchButtons.clear();
            drawEditChoiceButton(screen, framebuffer, centerX, buttonY, bw, BUTTON_HEIGHT, "B", "취소", 0);
            drawEditChoiceButton(screen, framebuffer, centerX + bw + 16, buttonY, bw, BUTTON_HEIGHT, "A", "가져오기", 1, Colors::Primary, Colors::PrimaryText);
        }

        void drawPKSMImportResult(TrainerViewScreen &screen, PKSEFramebuffer &framebuffer)
        {
            const auto &state = screen.pksmImport;
            const auto &r = state.importer.report();
            const bool failed = !r.error.empty();

            // Three outcomes share this screen: the file was unusable, the file was fine but held
            // nothing PKSE can store, and a completed import. They differ in what there is to say.
            std::string title, headline;
            if (failed)
            {
                title = "이 파일은 가져올 수 없습니다";
                headline = r.error;
            }
            else if (!state.committed)
            {
                title = "가져올 것이 없습니다";
                headline = "이 뱅크에는 PKSE가 저장할 수 있는 형식의 포켓몬이 없습니다.";
            }
            else
            {
                title = "가져오기 완료";
                headline = "포켓몬 " + std::to_string(r.placed) + "마리를 뱅크에 추가했습니다.";
            }

            struct Row
            {
                std::string label, value;
                bool warn;
            };
            std::vector<Row> rows;
            if (!failed)
            {
                if (state.committed)
                {
                    rows.push_back({"사용한 뱅크 박스", std::to_string(r.boxesUsed), false});
                    if (r.namesCarried)
                        rows.push_back({"가져온 박스 이름", std::to_string(r.namesCarried), false});
                    if (r.scattered)
                        rows.push_back({"빈 슬롯에 배치 (빈 박스 없음)", std::to_string(r.scattered), true});
                    if (r.overflow)
                        rows.push_back({"들어가지 못함 - 뱅크가 가득 참", std::to_string(r.overflow), true});
                }
                if (r.unsupported)
                    rows.push_back({"건너뜀 - PKSE 형식 없음", std::to_string(r.unsupported), true});
                if (r.damaged)
                    rows.push_back({"건너뜀 - 읽을 수 없는 기록", std::to_string(r.damaged), true});
            }

            // Wrap the headline by hand: an error string can be a sentence and a half.
            std::vector<std::string> headlineLines;
            {
                const int maxW = 900 - 56;
                std::string line;
                size_t searchStart = 0;
                while (searchStart <= headline.size())
                {
                    const size_t spacePosition = headline.find(' ', searchStart);
                    const std::string word = headline.substr(searchStart, (spacePosition == std::string::npos ? headline.size() : spacePosition) - searchStart);
                    const std::string candidate = line.empty() ? word : line + " " + word;
                    int textWidth, th;
                    framebuffer.measureText(candidate, textWidth, th, TextStyle::Body);
                    if (textWidth > maxW && !line.empty())
                    {
                        headlineLines.push_back(line);
                        line = word;
                    }
                    else
                    {
                        line = candidate;
                    }
                    if (spacePosition == std::string::npos)
                        break;
                    searchStart = spacePosition + 1;
                }
                if (!line.empty())
                    headlineLines.push_back(line);
            }

            const bool tail = state.committed && r.placed > 0;
            const int cardWidth = 900;
            const int cardHeight = 78 + static_cast<int>(headlineLines.size()) * 30 + 14 + static_cast<int>(rows.size()) * 30 + (tail ? 34 : 0) + 18 + BUTTON_HEIGHT + 20;
            const int cardX = (framebuffer.getWidth() - cardWidth) / 2;
            const int cardY = cardTop(framebuffer, cardHeight);

            int centerY = drawDialogFrame(framebuffer, cardX, cardY, cardWidth, cardHeight, title, failed ? Colors::Warning : Colors::Text);
            const int centerX = cardX + 28, cw = cardWidth - 56;

            for (const auto &l : headlineLines)
            {
                framebuffer.drawText(centerX, centerY, l, Colors::Text, TextStyle::Body);
                centerY += 30;
            }
            if (!rows.empty())
            {
                centerY += 6;
                framebuffer.drawHDivider(centerX, centerY, cw);
                centerY += 10;
                for (const auto &row : rows)
                    centerY += statRow(framebuffer, centerX, centerY, cw, "   " + row.label, row.value, Colors::TextDim, row.warn ? Colors::Warning : Colors::Text);
            }
            if (tail)
            {
                centerY += 8;
                framebuffer.drawText(centerX, centerY, "보관함을 나갈 때 저장을 선택해야 유지됩니다.", Colors::TextDim, TextStyle::Caption);
            }

            const int buttonY = cardY + cardHeight - BUTTON_HEIGHT - 16, bw = 220;
            const int boxX = cardX + (cardWidth - bw) / 2;
            screen.touchButtons.clear();
            // The only button on this dialog, so it takes the cancel id -- there is nothing to
            // confirm, just an outcome to dismiss.
            drawEditChoiceButton(screen, framebuffer, boxX, buttonY, bw, BUTTON_HEIGHT, "A", "확인", 0, Colors::Primary, Colors::PrimaryText);
        }
    }
}
