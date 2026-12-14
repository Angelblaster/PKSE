#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "UI/Dialogs/PickerDialog.h"
#include "UI/Dialogs/KeyboardDialog.h"
#include "UI/TrainerViewScreen.h"
#include "UI/Common.h"
#include "UI/ScreenChrome.h" // drawScrollbar
#include "UI/ListSearch.h"   // the shared search box
#include "UI/PKSEFramebuffer.h"
#include "Trainer/Trainer.h"     // getNatureName / getAbilityName
#include "Trainer/Inventory.h"   // InventoryItem -- what a pocket holds
#include "Names/MoveNames.h"     // getMoveName / getMoveCount
#include "Names/ItemNames.h"     // getItemNameFor -- every generation numbers items differently
#include "Pokemon/Gen1Tables.h"  // getItemNameGen1
#include "Pokemon/Gen2Tables.h"  // getItemNameGen2
#include "Enums/Ball.h"          // getBallName + MAX_BALL_GEN7 (Hisui-ball disambiguation)
#include "Enums/LanguageID.h"    // getLanguageName
#include "Enums/GameVersion.h"   // getGameVersionName (Origin picker)
#include "Names/LocationNames.h" // getMetLocationName (Met Location picker)
#include "Names/FormNames.h"     // getFormName (Form picker)
#include "Utils/HangulText.h" // withKoreanParticle -> 을/를, 은/는 agree with the name in the message

using namespace Trainer;

namespace UI
{
    namespace Dialogs
    {

        static const char *const GENDER_LABELS[3] = {"수컷", "암컷", "성별 없음"};

        int pickerOptionCount(PickerKind kind)
        {
            switch (kind)
            {
            case PickerKind::Nature:
                return 25;
            case PickerKind::Gender:
                return 3;
            case PickerKind::Move:
                return static_cast<int>(Names::getMoveCount());
            case PickerKind::Item:
                return static_cast<int>(getItemCount());
            case PickerKind::ItemG3:
                return static_cast<int>(Names::getItemCountG3());
            case PickerKind::ItemG1:
                return static_cast<int>(::Pokemon::MAX_ITEM_GEN1) + 1;
            case PickerKind::ItemG2:
                return static_cast<int>(::Pokemon::MAX_ITEM_GEN2) + 1;
            case PickerKind::Level:
                return 100;
            case PickerKind::Friendship:
                return 256;
            case PickerKind::Ball:
                return 38; // 0=(none) .. 37=Origin Ball
            case PickerKind::Ability:
                return 311; // AbilityNames covers ids 0-310 (through Gen 9)
            case PickerKind::Language:
                return 11; // 0-10 (6 is unused, shown as "-")
            case PickerKind::Origin:
                return 53; // version ids 0-52 (getGameVersionName)
            case PickerKind::MetLevel:
                return 100; // met level 1-100
            case PickerKind::MetLocation:
                return 0; // ids supplied via pickerOrder (caller sets count)
            case PickerKind::Form:
                return 0; // form count is species-dependent (caller sets count)
            case PickerKind::StatNature:
                return 25; // same 25 natures as the real nature
            case PickerKind::Species:
                return 1026; // ids 0-1025 (0 = None)
            // Pouch lists are supplied through pickerOrder, so the caller sets pickerCount.
            case PickerKind::PouchItem:
            case PickerKind::PouchItemG1:
            case PickerKind::PouchItemG2:
            case PickerKind::PouchItemG3:
            case PickerKind::Encounter: // the creator sets the count from its encounter list
                return 0;
            }
            return 0;
        }

        const char *pickerOptionLabel(PickerKind kind, int index)
        {
            switch (kind)
            {
            case PickerKind::Nature:
                return getNatureName(static_cast<uint8_t>(index));
            case PickerKind::Gender:
                return (index >= 0 && index < 3) ? GENDER_LABELS[index] : "?";
            case PickerKind::Move:
                return Names::getMoveName(static_cast<uint16_t>(index));
            case PickerKind::Item:
                return getItemName(static_cast<uint16_t>(index));
            case PickerKind::ItemG3:
                return Names::getItemNameG3(static_cast<uint16_t>(index));
            case PickerKind::ItemG1:
                return ::Pokemon::getItemNameGen1(static_cast<uint8_t>(index));
            case PickerKind::ItemG2:
                return ::Pokemon::getItemNameGen2(static_cast<uint8_t>(index));
            case PickerKind::Level:
            {
                static std::string text;
                text = std::to_string(index + 1);
                return text.c_str();
            }
            case PickerKind::Friendship:
            {
                static std::string text;
                text = std::to_string(index);
                return text.c_str();
            }
            case PickerKind::Ball:
                return Enums::getBallDisplayName(static_cast<uint8_t>(index));
            case PickerKind::Ability:
                return getAbilityName(static_cast<uint16_t>(index));
            case PickerKind::Language:
                return Enums::getLanguageDisplayName(static_cast<uint8_t>(index));
            case PickerKind::Origin:
            {
                static std::string text;
                text = Enums::getGameVersionDisplayName(static_cast<Enums::GameVersion>(index));
                return text.c_str();
            }
            case PickerKind::MetLevel:
            {
                static std::string text;
                text = std::to_string(index + 1);
                return text.c_str();
            }
            case PickerKind::MetLocation:
                return ""; // labelled in drawPickerDialog (needs the origin version)
            case PickerKind::Form:
                return ""; // labelled in drawPickerDialog (needs the species)
            case PickerKind::StatNature:
                return getNatureName(static_cast<uint8_t>(index));
            case PickerKind::Species:
                return getSpeciesName(static_cast<uint16_t>(index));
            case PickerKind::PouchItem:
                return getItemName(static_cast<uint16_t>(index));
            case PickerKind::PouchItemG3:
                return Names::getItemNameG3(static_cast<uint16_t>(index));
            case PickerKind::PouchItemG1:
                return ::Pokemon::getItemNameGen1(static_cast<uint8_t>(index));
            case PickerKind::PouchItemG2:
                return ::Pokemon::getItemNameGen2(static_cast<uint8_t>(index));
            case PickerKind::Encounter: // labelled through pickerRowLabel, which has the screen
                return "";
            }
            return "?";
        }

        const char *pickerTitle(PickerKind kind)
        {
            switch (kind)
            {
            case PickerKind::Nature:
                return "성격 선택";
            case PickerKind::Gender:
                return "성별 선택";
            case PickerKind::Move:
                return "기술 선택";
            case PickerKind::Item:
            case PickerKind::ItemG1:
            case PickerKind::ItemG2:
            case PickerKind::ItemG3:
                return "지닌 물건 선택";
            case PickerKind::Level:
                return "레벨 선택";
            case PickerKind::Friendship:
                return "친밀도 선택";
            case PickerKind::Ball:
                return "볼 선택";
            case PickerKind::Ability:
                return "특성 선택";
            case PickerKind::Language:
                return "언어 선택";
            case PickerKind::Origin:
                return "만난 게임 선택";
            case PickerKind::MetLevel:
                return "만난 레벨 선택";
            case PickerKind::MetLocation:
                return "만난 장소 선택";
            case PickerKind::Form:
                return "폼 선택";
            case PickerKind::StatNature:
                return "능력 성격 선택 (민트)";
            case PickerKind::Species:
                return "포켓몬 선택";
            case PickerKind::Encounter:
                return "어디서 만난 포켓몬으로 만들까요?";
            case PickerKind::PouchItem:
            case PickerKind::PouchItemG1:
            case PickerKind::PouchItemG2:
            case PickerKind::PouchItemG3:
                return "포켓에 도구 추가";
            }
            return "선택";
        }

        /// The encounter picker's two lines for a row, and whether PKSE reproduces it exactly.
        static void encounterRowText(const TrainerViewScreen &screen, int value, std::string &title, std::string &detail, bool &exact)
        {
            exact = true;
            if (value <= 0 || value > static_cast<int>(screen.creator.encounters.size()))
            {
                title = "인카운터 없이 만들기";
                detail = "기존 생성기 그대로: 이 게임의 기본 장소·오늘 날짜·낮은 레벨";
                return;
            }
            const Legality::CreatableEncounter &encounter = screen.creator.encounters[static_cast<size_t>(value - 1)];
            title = Legality::creatableEncounterTitle(encounter, screen.creator.pickedSpecies);
            detail = Legality::creatableEncounterDetail(encounter);
            exact = encounter.fidelity == Legality::EncounterFidelity::Exact;
        }

        std::string pickerRowLabel(const TrainerViewScreen &screen, PickerKind kind, int value)
        {
            if (kind == PickerKind::Encounter)
            {
                std::string title, detail;
                bool exact = true;
                encounterRowText(screen, value, title, detail, exact);
                return title + " " + detail;
            }
            if (kind == PickerKind::MetLocation)
                return Names::getMetLocationName(screen.pickerMetVersion, static_cast<uint16_t>(value));
            if (kind == PickerKind::Form)
            {
                const char *formName = Names::getFormName(screen.pickerFormSpecies, static_cast<uint8_t>(value), screen.pickerFormGroup);
                if (formName[0] != '\0')
                    return formName;
                return value == 0 ? std::string("기본") : ("폼 " + std::to_string(value));
            }
            if (kind == PickerKind::Ball && value >= static_cast<int>(Enums::Ball::LAPoke))
            {
                // BOTH BALL NUMBERINGS CAN BE IN ONE LIST. BDSP, Scarlet/Violet and Legends: Z-A
                // each hold a Hisui ball HOME carried in, so their picker runs 1-37 and four names
                // land twice -- Poke, Great and Ultra (4/28, 3/29, 2/30) and Heavy (20/34) -- because
                // the games really do call both of each by the same name. Unqualified, those rows
                // are a coin flip. Qualify the Hisui half, and only where the ambiguity is actually
                // on screen: the Legends: Arceus list offers no modern ball to be confused with, and
                // the Strange Ball needs nothing because its name is its own.
                bool listMixesNumberings = false;
                for (int offeredBall : screen.pickerOrder)
                {
                    if (offeredBall <= Enums::MAX_BALL_GEN7)
                    {
                        listMixesNumberings = true;
                        break;
                    }
                }
                if (listMixesNumberings)
                {
                    return std::string(Enums::getBallDisplayName(static_cast<uint8_t>(value))) + " (히스이)";
                }
            }
            const char *label = pickerOptionLabel(kind, value);
            return label != nullptr ? std::string(label) : std::string();
        }

        static bool isPouchPickerKind(PickerKind kind)
        {
            return kind == PickerKind::PouchItem || kind == PickerKind::PouchItemG1 || kind == PickerKind::PouchItemG2 || kind == PickerKind::PouchItemG3;
        }

        void drawPickerDialog(TrainerViewScreen &screen, PKSEFramebuffer &framebuffer)
        {
            const int screenWidth = framebuffer.getWidth(), H = framebuffer.getHeight();
            const PickerKind kind = screen.pickerKind;
            // Rows the user can see and move through: the filtered ones while a query is set.
            const int matchCount = screen.pickerVisibleCount();
            const int count = matchCount > 0 ? matchCount : 1;
            int selectedIndex = screen.pickerSel;
            if (selectedIndex < 0)
                selectedIndex = 0;
            if (selectedIndex >= count)
                selectedIndex = count - 1;

            // Dim behind + centered panel.
            framebuffer.drawFilledRect(0, 0, screenWidth, H, Color(0, 0, 0, 150));
            // The encounter step shows two lines a row -- the place, then how and in which game -- so
            // it is wider and its rows taller.
            const bool encounterList = kind == PickerKind::Encounter;
            const int panelWidth = encounterList ? 1000 : 560, ph = H - 120;
            const int panelX = (screenWidth - panelWidth) / 2, py = 60;
            framebuffer.drawFilledRoundedRect(panelX, py, panelWidth, ph, 16, Colors::Panel);
            framebuffer.drawRoundedRect(panelX, py, panelWidth, ph, 16, Colors::Accent, 2);

            // Title + position caption. A pouch picker opened to change an existing item's type says so
            // rather than "Add Item to Pouch".
            const char *title = (screen.itemPickerReplace && (kind == PickerKind::PouchItem || kind == PickerKind::PouchItemG2 || kind == PickerKind::PouchItemG3)) ? "바꿀 도구 선택" : pickerTitle(kind);
            framebuffer.drawText(panelX + 20, py + 16, title, Colors::Text, TextStyle::Heading);
            {
                std::string position = std::to_string(matchCount == 0 ? 0 : selectedIndex + 1) + " / " + std::to_string(matchCount);
                int previewWidth, phi;
                framebuffer.measureText(position, previewWidth, phi, TextStyle::Caption);
                framebuffer.drawText(panelX + panelWidth - 20 - previewWidth, py + 22, position, Colors::TextDim, TextStyle::Caption);
            }
            framebuffer.drawHDivider(panelX + 20, py + 52, panelWidth - 40);

            drawListSearchBox(framebuffer, panelX + 12, py + 60, panelWidth - 24, screen.pickerSearch, matchCount, screen.pickerCount);

            // Scrollable list window centered on the selection.
            const int rowH = encounterList ? 64 : 40;
            constexpr int panelFooterHeight = 48;
            const int listTop = py + 60 + listSearchBoxHeight() + 4;
            int listBottom = py + ph - panelFooterHeight;
            // While the keyboard types this picker's query, only the rows above it can be seen -- so
            // the window centres the selection among those, not among rows hidden under the keyboard.
            if (const KeyboardState *keyboard = activeKeyboard())
                listBottom = std::min(listBottom, keyboard->cardTop() - 8);
            int visible = (listBottom - listTop) / rowH;
            if (visible < 1)
                visible = 1;
            int first = selectedIndex - visible / 2;
            if (first > count - visible)
                first = count - visible;
            if (first < 0)
                first = 0;

            screen.touchButtons.clear();
            // the Ability picker reorders its options (legal abilities first) via screen.pickerOrder,
            // and the legal prefix renders green. Form and Gender filter rather than reorder (forms the
            // game can't hold are dropped; so are genders the species can't be), but they need the same
            // row -> value indirection. Every other kind stays identity-indexed (row == value).
            //
            // A kind that fills pickerOrder and is missing from this list is the sharp edge: labels would
            // keep using the row index while the write uses pickerOrder, naming one value and writing
            // another with nothing on screen to show it.
            const bool reorder = screen.pickerUsesOrder();
            for (int index = 0; index < visible && (first + index) < matchCount; ++index)
            {
                const int entryIndex = first + index;                       // visible row
                const int row = screen.pickerRowForVisibleIndex(entryIndex); // row in the full list
                if (row < 0)
                    continue;
                const int value = (reorder && row < static_cast<int>(screen.pickerOrder.size())) ? screen.pickerOrder[row] : row;
                const int rectY = listTop + index * rowH;
                const bool isSelected = (entryIndex == selectedIndex);
                if (isSelected)
                {
                    framebuffer.drawFilledRoundedRect(panelX + 12, rectY, panelWidth - 24, rowH - 4, 8, Colors::Selected);
                    framebuffer.drawRoundedRect(panelX + 12, rectY, panelWidth - 24, rowH - 4, 8, Colors::Accent, 2);
                }
                const bool legal = reorder && row < screen.pickerLegalCount;
                const Color rowColor = legal ? Color(120, 210, 130) : (isSelected ? Colors::Text : Colors::TextDim);
                if (encounterList)
                {
                    std::string title, detail;
                    bool exact = true;
                    encounterRowText(screen, value, title, detail, exact);
                    framebuffer.drawText(panelX + 28, rectY + 6, title, isSelected ? Colors::Text : Colors::TextDim);
                    framebuffer.drawText(panelX + 28, rectY + 34, detail, exact ? Colors::TextDim : Colors::Orange, TextStyle::Caption);
                    screen.touchButtons.push_back({entryIndex, panelX + 12, rectY, panelWidth - 24, rowH - 4});
                    continue;
                }
                const std::string label = pickerRowLabel(screen, kind, value);
                framebuffer.drawText(panelX + 28, rectY + (rowH - 4 - framebuffer.lineHeight(TextStyle::Body)) / 2, label, rowColor);
                // id = option row
                screen.touchButtons.push_back({entryIndex, panelX + 12, rectY, panelWidth - 24, rowH - 4});
            }

            // Add Item and Change Item To leave out every item the pocket already holds, since adding one
            // again could only duplicate it. Left unsaid, an item the player holds reads as missing.
            const std::vector<InventoryItem> *pouch = (isPouchPickerKind(kind) && screen.selectedCategory >= 0 && screen.selectedCategory < static_cast<int>(screen.trainer.items.size())) ? &screen.trainer.items[screen.selectedCategory] : nullptr;
            const bool pouchHoldsItems = pouch != nullptr && std::any_of(pouch->begin(), pouch->end(), [](const InventoryItem &pouchItem) { return pouchItem.count > 0; });

            if (matchCount == 0)
            {
                framebuffer.drawText(panelX + 28, listTop + 8, "검색과 일치하는 항목이 없습니다.", Colors::TextDim);
                int emptyStateY = listTop + 8 + framebuffer.lineHeight(TextStyle::Body) + 4;
                framebuffer.drawText(panelX + 28, emptyStateY, "Y로 검색어를 바꾸거나, 지우면 전체 목록을 볼 수 있습니다.", Colors::TextDim, TextStyle::Caption);
                emptyStateY += framebuffer.lineHeight(TextStyle::Caption) + 10;

                // The met list is IN-WORLD PLACES only. Who an egg came FROM -- "Nursery Couple",
                // "a treasure hunter", Riley -- is a different bank of ids and belongs to the Egg Loc
                // field, so searching for one here correctly finds nothing. Correctly is not the same
                // as usefully: the reporter who went looking for "Nursery Couple" got this blank panel
                // and no way to know the entry exists one row away. Say where it is.
                if (kind == PickerKind::MetLocation && !screen.pickerMetIsEgg)
                {
                    const Names::LocationTable eggSources = Names::getEggSourceLocationTable(screen.pickerMetVersion);
                    const char *matchedSource = nullptr;
                    for (uint16_t sourceIndex = 0; sourceIndex < eggSources.count && !matchedSource; ++sourceIndex)
                        if (eggSources.names[sourceIndex][0] != '\0' && screen.pickerSearch.matches(eggSources.names[sourceIndex]))
                            matchedSource = eggSources.names[sourceIndex];
                    if (matchedSource)
                    {
                        framebuffer.drawText(panelX + 28, emptyStateY, std::string("\"") + matchedSource + "\"" + Utils::koreanParticleFor(std::string(matchedSource), Utils::KoreanParticle::Topic) + " 장소가 아니라 알을 받은 곳입니다.", Colors::Accent, TextStyle::Caption);
                        framebuffer.drawText(panelX + 28, emptyStateY + framebuffer.lineHeight(TextStyle::Caption) + 4, "알을 받은 장소 항목에서 설정해 주세요.", Colors::Accent, TextStyle::Caption);
                    }
                }

                if (pouch != nullptr)
                {
                    const auto matchedPouchItem = std::find_if(pouch->begin(), pouch->end(), [&](const InventoryItem &pouchItem) {
                            return pouchItem.count > 0 && screen.pickerSearch.matches(pickerOptionLabel(kind, pouchItem.itemId));
                        });
                    if (matchedPouchItem != pouch->end())
                    {
                        framebuffer.drawText(panelX + 28, emptyStateY, std::string("\"") + pickerOptionLabel(kind, matchedPouchItem->itemId) + "\"" + Utils::koreanParticleFor(std::string(pickerOptionLabel(kind, matchedPouchItem->itemId)), Utils::KoreanParticle::Topic) + " 이미 이 포켓에 있습니다 (x" + std::to_string(matchedPouchItem->count) + ").", Colors::Accent, TextStyle::Caption);
                        framebuffer.drawText(panelX + 28, emptyStateY + framebuffer.lineHeight(TextStyle::Caption) + 4, "개수는 포켓 목록에서 바꿔 주세요.", Colors::Accent, TextStyle::Caption);
                    }
                }
            }

            // Scrollbar on the panel's right edge (same thumb as everywhere else) when the list overflows.
            drawScrollbar(framebuffer, panelX + panelWidth - 14, listTop, visible * rowH, matchCount * rowH, first * rowH);

            if (pouchHoldsItems)
            {
                const int footerTextY = framebuffer.textYCenteredOn(py + ph - panelFooterHeight / 2, TextStyle::Caption);
                framebuffer.drawText(panelX + 28, footerTextY, "이미 포켓에 있는 도구는 여기에 표시되지 않습니다.", Colors::TextDim, TextStyle::Caption);
            }


            // No hint strip in the card. The screen's nav bar is the ONE place controls are listed; a
            // second copy right above it is two rows of buttons for one dialog, saying different things.
            // TrainerViewScreen's instruction chain names this picker's keys while it is open, and
            // PokemonDetailsModal does the same when it is drawn over the details page.
        }
    }
}
