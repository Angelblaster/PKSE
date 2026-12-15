#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "Legality/EncounterCreate.h"
#include "Enums/GameVersion.h"
#include "Legality/EncounterMatch.h" // buildEncounterChain -- the same ancestors the matcher walks
#include "Legality/EncounterTable.h"
#include "Names/LocationNames.h"
#include "Pokemon/EvolutionTable.h" // EVO_MAX_CHAIN
#include "Pokemon/FormInfo.h"       // getGenderRatio, correctEncryptionConstantForForm, isFormChangeable
#include "Legality/OverworldSeed.h" // Xoroshiro128Plus, the Legends: Arceus entity draw
#include "Pokemon/Moveset8LA.h"      // Legends: Arceus learnsets, mastery levels, move shops
#include "Pokemon/PIDSearch.h"      // findPID -- the Gen 5 PID rules; the Wurmple line
#include "Pokemon/AbilityInfo.h"     // getAbilitySlots -- Legends: Arceus draws the slot
#include "Pokemon/Pokemon3FRLG.h"    // unownFormFromPID -- a Gen 3 Unown's letter is its PID's
#include "Pokemon/Pokemon8LA.h"      // move shop records, Alpha move, size scalars
#include "Names/MoveInfo.h"          // getMoveBasePP
#include "Pokemon/Pokemon.h"
#include "Pokemon/PokemonTypes.h" // getPokemonTypes -- Scarlet/Violet's Tera type
#include "Trainer/Trainer.h"      // getSpeciesName
#include "Utils/HelperUtilities.h"
#include "Utils/Logger.h"

namespace Legality
{
    namespace
    {
        constexpr uint8_t LAST_VERSION_ID = 52; // Legends: Z-A, the newest origin byte PKSE knows
        constexpr uint16_t LOCATION_SEARCH_LIMIT = 1000;

        int generationOf(Enums::GameVersion group)
        {
            return Enums::getVersionGeneration(Enums::getGroupRepVersion(group));
        }

        /// The game of `group` a row is placed in: the open save's own when the row exists there,
        /// else the first of the row's games.
        Enums::GameVersion versionFor(const EncounterRow &row, Enums::GameVersion group, Enums::GameVersion saveVersion)
        {
            const uint8_t saveBit = encounterVersionBit(saveVersion);
            if (saveBit != 0 && Enums::getGameGroup(saveVersion) == group && (row.versions & saveBit) != 0)
            {
                return saveVersion;
            }
            for (uint8_t versionId = 1; versionId <= LAST_VERSION_ID; ++versionId)
            {
                const auto version = static_cast<Enums::GameVersion>(versionId);
                if (Enums::getGameGroup(version) != group)
                {
                    continue;
                }
                const uint8_t bit = encounterVersionBit(version);
                if (bit != 0 && (row.versions & bit) != 0)
                {
                    return version;
                }
            }
            return Enums::GameVersion::Invalid;
        }

        /// A real place for a row: the row's own location, or for a region-wide row (a roamer, a
        /// Sword/Shield den anywhere in the Wild Area) the first location it accepts that has a name.
        uint16_t concreteLocation(const EncounterRow &row, Enums::GameVersion version)
        {
            if (row.location < ENCOUNTER_LOCATION_SWSH_WILDAREA)
            {
                return row.location;
            }
            for (uint16_t location = 1; location < LOCATION_SEARCH_LIMIT; ++location)
            {
                const char *name = Names::getMetLocationName(static_cast<uint8_t>(version), location);
                if (encounterLocationMatches(row.location, location) && name != nullptr && name[0] != '\0')
                {
                    return location;
                }
            }
            return row.location;
        }

        /// Can the creator build from this row at all? See the header for what is left out.
        bool isCreatable(const EncounterRow &row)
        {
            if ((row.flags & (ENCOUNTER_FLAG_EGG | ENCOUNTER_FLAG_CURRY_ONLY)) != 0)
            {
                return false;
            }
            return row.kind == ENCOUNTER_KIND_WILD || row.kind == ENCOUNTER_KIND_STATIC || row.kind == ENCOUNTER_KIND_GIFT;
        }

        /// Does the creator reproduce what PKHeX verifies of this row? Named per game because the
        /// answer IS per game: each game's encounters are generated -- and checked -- its own way.
        EncounterFidelity fidelityOf(const EncounterRow &row, Enums::GameVersion group, uint16_t metSpecies)
        {
            constexpr uint16_t pokewalkerLocation = 233; // HeartGold/SoulSilver's Pokewalker: its own PID method
            constexpr uint16_t mespritSpecies = 481;
            constexpr uint16_t cresseliaSpecies = 488;
            const int generation = generationOf(group);
            if (generation == 3 || generation == 4)
            {
                // Method 1 for the fixed encounters and Method H/J/K for a wild slot (the listing
                // checks a slot exists to draw from). Gen 3 roamers carry truncated IVs, and the
                // Pokewalker has an RNG of its own.
                if (row.location == ENCOUNTER_LOCATION_ROAMER3 || row.location == pokewalkerLocation)
                {
                    return EncounterFidelity::RandomSeed;
                }
                return EncounterFidelity::Exact;
            }
            switch (group)
            {
            case Enums::GameVersion::BDSP:
                // The two roamers are Roaming8bRNG's; the rest are not seed-checked.
                return (metSpecies == mespritSpecies || metSpecies == cresseliaSpecies) && row.kind == ENCOUNTER_KIND_STATIC ? EncounterFidelity::RandomSeed : EncounterFidelity::Exact;
            case Enums::GameVersion::ZA:
                return EncounterFidelity::RandomSeed; // every spawn traces back to a seed
            default:
                return EncounterFidelity::Exact;
            }
        }

        const char *kindLabel(uint8_t kind)
        {
            switch (kind)
            {
            case ENCOUNTER_KIND_WILD:
                return "야생";
            case ENCOUNTER_KIND_STATIC:
                return "고정 심볼";
            case ENCOUNTER_KIND_GIFT:
                return "선물";
            default:
                return "인카운터";
            }
        }

        // ---- The classic games' RNG (PKHeX LCRNG, ClassicEraRNG) -------------------------------

        constexpr uint32_t LCRNG_MULTIPLIER = 0x41C64E6D;
        constexpr uint32_t LCRNG_INCREMENT = 0x00006073;

        uint32_t nextHigh16(uint32_t &seed)
        {
            seed = seed * LCRNG_MULTIPLIER + LCRNG_INCREMENT;
            return seed >> 16;
        }

        bool isShinyClassic(uint32_t trainerID32, uint32_t currentPID)
        {
            constexpr uint32_t classicShinyThreshold = 8;
            return (((trainerID32 >> 16) ^ (trainerID32 & 0xFFFF)) ^ ((currentPID >> 16) ^ (currentPID & 0xFFFF))) < classicShinyThreshold;
        }

        /**
         * PKHeX EncounterStatic3/4.SetMethod1: from a random seed, two calls make the PID (low half
         * first) and the next two the IVs. Draws seeds until the spread meets what the encounter
         * fixes -- shininess, gender, nature -- exactly as PKHeX's generator does.
         */
        bool generateMethod1(const EncounterRow &row, uint32_t trainerID32, uint8_t genderRatio, uint32_t &newPID, uint32_t &ivValue)
        {
            constexpr uint32_t attemptLimit = 50000000;
            const bool wantShiny = row.shiny == ENCOUNTER_SHINY_ALWAYS;
            for (uint32_t attemptIndex = 0; attemptIndex < attemptLimit; ++attemptIndex)
            {
                uint32_t seed = Utils::rand32();
                const uint32_t lowHalf = nextHigh16(seed);
                const uint32_t highHalf = nextHigh16(seed);
                const uint32_t candidatePID = (highHalf << 16) | lowHalf;
                if (isShinyClassic(trainerID32, candidatePID) != wantShiny)
                {
                    continue;
                }
                if (row.nature != ENCOUNTER_NATURE_ANY && candidatePID % 25 != row.nature)
                {
                    continue;
                }
                if (row.gender != ENCOUNTER_GENDER_ANY && Pokemon::genderFromPID(candidatePID, genderRatio) != row.gender)
                {
                    continue;
                }
                const uint32_t firstIVs = nextHigh16(seed) & 0x7FFF;
                const uint32_t secondIVs = nextHigh16(seed) & 0x7FFF;
                newPID = candidatePID;
                ivValue = (secondIVs << 15) | firstIVs;
                return true;
            }
            return false;
        }

        /// The six IVs of a Gen 3/4 IV32, in setIV's order (HP ATK DEF SPE SPA SPD).
        void applyIV32(Pokemon::Pokemon &pokemon, uint32_t ivValue)
        {
            for (int statIndex = 0; statIndex < 6; ++statIndex)
            {
                pokemon.setIV(statIndex, static_cast<uint8_t>((ivValue >> (statIndex * 5)) & 0x1F));
            }
        }

        /// At least `count` IVs at 31, the rest as they were.
        void guaranteeFlawlessIVs(Pokemon::Pokemon &pokemon, int guaranteedCount)
        {
            const uint8_t current[6] = {pokemon.ivHP(), pokemon.ivATK(), pokemon.ivDEF(), pokemon.ivSPE(), pokemon.ivSPA(), pokemon.ivSPD()};
            int flawless = 0;
            for (uint8_t value : current)
            {
                flawless += value == 31 ? 1 : 0;
            }
            for (int guardIndex = 0; flawless < guaranteedCount && guardIndex < 64; ++guardIndex)
            {
                const int statIndex = static_cast<int>(Utils::rand32() % 6);
                const uint8_t now[6] = {pokemon.ivHP(), pokemon.ivATK(), pokemon.ivDEF(), pokemon.ivSPE(), pokemon.ivSPA(), pokemon.ivSPD()};
                if (now[statIndex] == 31)
                {
                    continue;
                }
                pokemon.setIV(statIndex, 31);
                ++flawless;
            }
        }

        // ---- Gen 3 and 4 wild slots: PKHeX GenerateMethodH / J / K, with no lead ----------------
        //
        // A wild Pokemon of these games is drawn from one unbroken run of RNG calls -- whether the
        // encounter happens at all, which slot of the area, the level, the nature, then PID pairs
        // until one has that nature, then the IVs -- and PKHeX walks that run BACKWARDS from the PID
        // to the slot (MethodH/J/K.GetSeed). So the creator draws the run forwards exactly as the
        // game does. Where PKHeX's own generator and its checker read a slot or a frame differently,
        // the checker is followed: it is what reports the Pokemon.

        constexpr uint32_t LCRNG_REVERSE_MULTIPLIER = 0xEEB9EB65;
        constexpr uint32_t LCRNG_REVERSE_INCREMENT = 0x0A3561A1;
        constexpr uint32_t CLASSIC_WILD_ATTEMPT_LIMIT = 20000000;

        uint32_t previousSeed(uint32_t seed)
        {
            return seed * LCRNG_REVERSE_MULTIPLIER + LCRNG_REVERSE_INCREMENT;
        }

        uint32_t advanceSeed(uint32_t seed)
        {
            return seed * LCRNG_MULTIPLIER + LCRNG_INCREMENT;
        }

        enum class ClassicWildMethod : uint8_t
        {
            MethodH, ///< Ruby/Sapphire/Emerald and FireRed/LeafGreen
            MethodJ, ///< Diamond/Pearl and Platinum
            MethodK, ///< HeartGold/SoulSilver
        };

        ClassicWildMethod classicWildMethodOf(Enums::GameVersion group)
        {
            if (generationOf(group) == 3)
            {
                return ClassicWildMethod::MethodH;
            }
            return group == Enums::GameVersion::HGSS ? ClassicWildMethod::MethodK : ClassicWildMethod::MethodJ;
        }

        constexpr uint8_t SLOT_ROLL_INVALID = 0xFF;

        /// SlotMethodH/J.GetRegular: the twelve-slot grass table, from a 0-99 roll.
        uint8_t regularSlotFromRoll(uint32_t roll)
        {
            constexpr uint8_t upperBounds[12] = {20, 40, 50, 60, 70, 80, 85, 90, 94, 98, 99, 100};
            for (uint8_t slotNumber = 0; slotNumber < 12; ++slotNumber)
            {
                if (roll < upperBounds[slotNumber])
                {
                    return slotNumber;
                }
            }
            return SLOT_ROLL_INVALID;
        }

        /// SlotMethodH.GetSurf: surfing, and Gen 3's Rock Smash.
        uint8_t surfSlotFromRoll(uint32_t roll)
        {
            constexpr uint8_t upperBounds[5] = {60, 90, 95, 99, 100};
            for (uint8_t slotNumber = 0; slotNumber < 5; ++slotNumber)
            {
                if (roll < upperBounds[slotNumber])
                {
                    return slotNumber;
                }
            }
            return SLOT_ROLL_INVALID;
        }

        /// One slot table by its upper bounds (each slot covers the rolls below its bound).
        uint8_t slotFromBounds(uint32_t roll, const uint8_t *upperBounds, uint8_t slotCount)
        {
            for (uint8_t slotNumber = 0; slotNumber < slotCount; ++slotNumber)
            {
                if (roll < upperBounds[slotNumber])
                {
                    return slotNumber;
                }
            }
            return SLOT_ROLL_INVALID;
        }

        /// PKHeX SlotMethodH.GetSlot -- the slot a Gen 3 encounter-slot roll lands on.
        uint8_t slotFromRollMethodH(uint8_t slotType, uint32_t slotRoll)
        {
            const uint32_t roll = slotRoll % 100;
            constexpr uint8_t oldRodBounds[2] = {70, 100};
            constexpr uint8_t goodRodBounds[3] = {60, 80, 100};
            constexpr uint8_t superRodBounds[5] = {40, 80, 95, 99, 100};
            switch (slotType)
            {
            case ENCOUNTER_SLOT3_GRASS:
                return regularSlotFromRoll(roll);
            case ENCOUNTER_SLOT3_SURF:
            case ENCOUNTER_SLOT3_ROCK_SMASH:
                return surfSlotFromRoll(roll);
            case ENCOUNTER_SLOT3_OLD_ROD:
                return slotFromBounds(roll, oldRodBounds, 2);
            case ENCOUNTER_SLOT3_GOOD_ROD:
                return slotFromBounds(roll, goodRodBounds, 3);
            case ENCOUNTER_SLOT3_SUPER_ROD:
                return slotFromBounds(roll, superRodBounds, 5);
            case ENCOUNTER_SLOT3_SWARM_GRASS50:
            case ENCOUNTER_SLOT3_SWARM_FISH50:
                return roll < 50 ? 0 : SLOT_ROLL_INVALID;
            default:
                return SLOT_ROLL_INVALID;
            }
        }

        /// PKHeX SlotMethodJ.GetSlot -- Diamond/Pearl/Platinum divide the roll by 656 rather than
        /// take it mod 100, and their Old Rod shares the surfing table.
        uint8_t slotFromRollMethodJ(uint8_t slotType, uint32_t slotRoll)
        {
            const uint32_t roll = slotRoll / 656;
            constexpr uint8_t superRodBounds[5] = {40, 80, 95, 99, 100};
            switch (slotType)
            {
            case ENCOUNTER_SLOT4_OLD_ROD:
            case ENCOUNTER_SLOT4_SURF:
                return surfSlotFromRoll(roll);
            case ENCOUNTER_SLOT4_GOOD_ROD:
            case ENCOUNTER_SLOT4_SUPER_ROD:
                return slotFromBounds(roll, superRodBounds, 5);
            case ENCOUNTER_SLOT4_HONEY_TREE:
                return 0; // the tree's own roll picked it already; MethodJ.IsSlotValid accepts any
            default:
                return regularSlotFromRoll(roll);
            }
        }

        bool isSafariSlotType4(uint8_t slotType)
        {
            return slotType >= ENCOUNTER_SLOT4_SAFARI_GRASS;
        }

        /// PKHeX SlotMethodK.GetSlot. HeartGold/SoulSilver's Safari Zone rolls mod 10 for one of its
        /// ten slots; the Bug-Catching Contest's table counts down from its rarest slot.
        uint8_t slotFromRollMethodK(uint8_t slotType, uint32_t slotRoll)
        {
            if (isSafariSlotType4(slotType))
            {
                return static_cast<uint8_t>(slotRoll % 10);
            }
            const uint32_t roll = slotRoll % 100;
            constexpr uint8_t rodBounds[5] = {40, 70, 85, 95, 100};
            constexpr uint8_t headbuttBounds[6] = {50, 65, 80, 90, 95, 100};
            constexpr uint8_t bugContestBounds[10] = {5, 10, 15, 20, 30, 40, 50, 60, 80, 100};
            switch (slotType)
            {
            case ENCOUNTER_SLOT4_GRASS:
                return regularSlotFromRoll(roll);
            case ENCOUNTER_SLOT4_SURF:
                return surfSlotFromRoll(roll);
            case ENCOUNTER_SLOT4_OLD_ROD:
            case ENCOUNTER_SLOT4_GOOD_ROD:
            case ENCOUNTER_SLOT4_SUPER_ROD:
                return slotFromBounds(roll, rodBounds, 5);
            case ENCOUNTER_SLOT4_ROCK_SMASH:
                return roll >= 80 ? 1 : 0;
            case ENCOUNTER_SLOT4_HEADBUTT:
            case ENCOUNTER_SLOT4_HEADBUTT_SPECIAL:
                return slotFromBounds(roll, headbuttBounds, 6);
            case ENCOUNTER_SLOT4_BUG_CONTEST:
            {
                const uint8_t fromRarest = slotFromBounds(roll, bugContestBounds, 10);
                return fromRarest == SLOT_ROLL_INVALID ? SLOT_ROLL_INVALID : static_cast<uint8_t>(9 - fromRarest);
            }
            default:
                return SLOT_ROLL_INVALID;
            }
        }

        uint8_t slotFromRoll(ClassicWildMethod method, uint8_t slotType, uint32_t slotRoll)
        {
            switch (method)
            {
            case ClassicWildMethod::MethodH:
                return slotFromRollMethodH(slotType, slotRoll);
            case ClassicWildMethod::MethodJ:
                return slotFromRollMethodJ(slotType, slotRoll);
            default:
                return slotFromRollMethodK(slotType, slotRoll);
            }
        }

        bool isFishingSlot(ClassicWildMethod method, uint8_t slotType)
        {
            if (method == ClassicWildMethod::MethodH)
            {
                return slotType == ENCOUNTER_SLOT3_OLD_ROD || slotType == ENCOUNTER_SLOT3_GOOD_ROD || slotType == ENCOUNTER_SLOT3_SUPER_ROD;
            }
            const bool rod = slotType == ENCOUNTER_SLOT4_OLD_ROD || slotType == ENCOUNTER_SLOT4_GOOD_ROD || slotType == ENCOUNTER_SLOT4_SUPER_ROD;
            const bool safariRod = slotType == ENCOUNTER_SLOT4_SAFARI_OLD_ROD || slotType == ENCOUNTER_SLOT4_SAFARI_GOOD_ROD || slotType == ENCOUNTER_SLOT4_SAFARI_SUPER_ROD;
            return rod || (method == ClassicWildMethod::MethodK && safariRod);
        }

        /// MethodJ/K.GetRodRate: the percentage a rod hooks at.
        uint32_t rodRateOf(uint8_t slotType)
        {
            switch (slotType)
            {
            case ENCOUNTER_SLOT4_OLD_ROD:
            case ENCOUNTER_SLOT4_SAFARI_OLD_ROD:
                return 25;
            case ENCOUNTER_SLOT4_GOOD_ROD:
            case ENCOUNTER_SLOT4_SAFARI_GOOD_ROD:
                return 50;
            case ENCOUNTER_SLOT4_SUPER_ROD:
            case ENCOUNTER_SLOT4_SAFARI_SUPER_ROD:
                return 75;
            default:
                return 0;
            }
        }

        /**
         * Does the RNG call before the slot roll let the encounter happen? PKHeX
         * MethodH/J/K.CheckEncounterActivation with no lead: Gen 3's Rock Smash against the area's
         * rate (with the White Flute PKHeX assumes), Diamond/Pearl/Platinum's and HeartGold/
         * SoulSilver's rods, HeartGold/SoulSilver's Rock Smash. Everything else is triggered by Sweet
         * Scent and needs no call. Only the paths that need no lead are taken -- PKHeX also accepts
         * a near miss with Suction Cups or Illuminate leading, which would make the Pokemon depend
         * on a lead it cannot show.
         */
        bool passesEncounterActivation(ClassicWildMethod method, const ClassicWildSlot &slot, uint32_t seed)
        {
            constexpr uint8_t coronetFeebasAreaRate = 255; // EncounterArea4.IsCoronetFeebasArea
            constexpr uint16_t feebasSpecies = 349;
            const uint32_t roll = seed >> 16;
            switch (method)
            {
            case ClassicWildMethod::MethodH:
            {
                if (slot.slotType != ENCOUNTER_SLOT3_ROCK_SMASH)
                {
                    return true;
                }
                constexpr uint32_t maximumEncounterRate = 2880;
                uint32_t encounterRate = slot.areaRate * 16u;
                encounterRate += encounterRate >> 1; // the White Flute PKHeX assumes
                return roll % maximumEncounterRate < encounterRate;
            }
            case ClassicWildMethod::MethodJ:
            {
                if (!isFishingSlot(method, slot.slotType))
                {
                    return true;
                }
                uint32_t hookSeed = seed;
                if (slot.areaRate == coronetFeebasAreaRate)
                {
                    // Mt. Coronet B1F rolls whether a Feebas tile replaces the slots between the hook
                    // and the slot roll; Feebas needs that roll to pass (MethodJ.IsValidCoronetB1F).
                    if (slot.species == feebasSpecies && (roll >> 15) != 1)
                    {
                        return false;
                    }
                    hookSeed = previousSeed(seed);
                }
                return (hookSeed >> 16) / 656 < rodRateOf(slot.slotType);
            }
            default:
            {
                if (isFishingSlot(method, slot.slotType))
                {
                    // A following Pokemon with high friendship adds 50, which PKHeX assumes.
                    return roll % 100 < rodRateOf(slot.slotType) + 50;
                }
                if (slot.slotType == ENCOUNTER_SLOT4_ROCK_SMASH)
                {
                    return roll % 100 < slot.areaRate;
                }
                return true;
            }
            }
        }

        /// Is there a level roll? Gen 3 always rolls one; Gen 4 leaves grass at its slot's fixed level,
        /// and HeartGold/SoulSilver the Safari Zone too (SlotType4 IsLevelRandDPPt / IsLevelRandHGSS).
        bool rollsLevel(ClassicWildMethod method, uint8_t slotType)
        {
            switch (method)
            {
            case ClassicWildMethod::MethodH:
                return true;
            case ClassicWildMethod::MethodJ:
                return slotType != ENCOUNTER_SLOT4_GRASS;
            default:
                return slotType != ENCOUNTER_SLOT4_GRASS && !isSafariSlotType4(slotType);
            }
        }

        uint8_t levelFromRoll(ClassicWildMethod method, const ClassicWildSlot &slot, uint32_t levelRoll)
        {
            if (method == ClassicWildMethod::MethodJ && slot.slotType == ENCOUNTER_SLOT4_HONEY_TREE)
            {
                return static_cast<uint8_t>(5 + levelRoll / 0x1745); // MethodJ.GetHoneyTreeLevel: 5-15
            }
            const uint32_t levelSpan = 1u + slot.levelMax - slot.levelMin;
            return static_cast<uint8_t>(slot.levelMin + levelRoll % levelSpan);
        }

        uint32_t natureFromRoll(ClassicWildMethod method, uint32_t natureRoll)
        {
            return method == ClassicWildMethod::MethodJ ? natureRoll / 0xA3E : natureRoll % 25;
        }

        /// MethodK.IsAny31: one of the three IVs in a 15-bit IV half is 31.
        bool hasAny31(uint32_t ivHalf)
        {
            return (ivHalf & 0x1F) == 0x1F || ((ivHalf >> 5) & 0x1F) == 0x1F || ((ivHalf >> 10) & 0x1F) == 0x1F;
        }

        /// What one draw decides about the Pokemon.
        struct ClassicWildDraw
        {
            uint32_t drawnPID = 0;
            uint32_t drawnIV32 = 0;
            uint8_t metLevel = 0;
            int drawnForm = -1; ///< a form the draw settles (Gen 4 Unown), -1 when it settles none
        };

        /**
         * PKHeX GenerateMethodH.SetRandom / GenerateMethodJ.SetRandomJ / GenerateMethodK.SetRandomK,
         * with no lead and no criteria but a non-shiny result and, for the Wurmple line, the line the
         * picked species needs.
         *
         * One departure, deliberately: once a PID pair has the rolled nature, anything else it fails
         * sends the draw back to a new slot roll rather than on to the next pair. PKHeX's Method H
         * skips a pair for being shiny BEFORE testing its nature, and a skipped pair that had the
         * nature ends the window its own checker walks back through -- so that Pokemon would be
         * reported. Here every pair between the nature roll and the PID lacks the nature.
         */
        bool drawClassicWildRegular(ClassicWildMethod method, const ClassicWildSlot &slot, uint32_t trainerID32, int wantWurmpleEvolution, ClassicWildDraw &draw)
        {
            constexpr uint8_t hoennSafariZoneLocation = 57; // PKHeX Locations.SafariLocation_RSE
            constexpr uint8_t johtoSafariZoneLocation = 202; // PKHeX Locations4.SafariLocation_HGSS
            constexpr uint16_t unownSpecies = 201;
            constexpr uint8_t solaceonUnownForm = 8; // GenerateMethodJ: the I that one of the rooms always holds
            // Ruby/Sapphire/Emerald's Safari Zone makes one more call between the level and the nature
            // when no Pokeblock is set (MethodH.TryGetMatchNoLead).
            const bool hoennSafari = method == ClassicWildMethod::MethodH && slot.location == hoennSafariZoneLocation;
            // HeartGold/SoulSilver redraw a Bug-Catching Contest or Safari Zone Pokemon, up to four
            // times, until one of its IVs is 31 (EncounterSlot4.IsRerollMinimum31).
            const bool rerollsForA31 = method == ClassicWildMethod::MethodK && (slot.slotType == ENCOUNTER_SLOT4_BUG_CONTEST || slot.location == johtoSafariZoneLocation);
            const bool levelRolled = rollsLevel(method, slot.slotType);

            uint32_t seed = Utils::rand32();
            for (uint32_t attemptIndex = 0; attemptIndex < CLASSIC_WILD_ATTEMPT_LIMIT; ++attemptIndex)
            {
                if (!passesEncounterActivation(method, slot, seed))
                {
                    seed = advanceSeed(seed);
                    continue;
                }
                if (slotFromRoll(method, slot.slotType, nextHigh16(seed)) != slot.slotNumber)
                {
                    continue;
                }
                const uint32_t levelRoll = levelRolled ? nextHigh16(seed) : 0;
                if (hoennSafari)
                {
                    nextHigh16(seed);
                }
                const uint32_t nature = natureFromRoll(method, nextHigh16(seed));
                uint32_t candidatePID = 0;
                do
                {
                    const uint32_t lowHalf = nextHigh16(seed);
                    const uint32_t highHalf = nextHigh16(seed);
                    candidatePID = (highHalf << 16) | lowHalf;
                }
                while (candidatePID % 25 != nature);
                if (isShinyClassic(trainerID32, candidatePID))
                {
                    continue;
                }
                if (wantWurmpleEvolution >= 0 && Pokemon::wurmpleEvolutionFromPID(candidatePID) != wantWurmpleEvolution)
                {
                    continue;
                }
                const uint32_t firstIVs = nextHigh16(seed) & 0x7FFF;
                const uint32_t secondIVs = nextHigh16(seed) & 0x7FFF;
                if (rerollsForA31 && !hasAny31(firstIVs) && !hasAny31(secondIVs))
                {
                    continue;
                }
                draw.drawnPID = candidatePID;
                draw.drawnIV32 = (secondIVs << 15) | firstIVs;
                draw.metLevel = levelRolled ? levelFromRoll(method, slot, levelRoll) : slot.levelMin;
                draw.drawnForm = -1;
                if (slot.species == unownSpecies && method == ClassicWildMethod::MethodJ)
                {
                    draw.drawnForm = solaceonUnownForm;
                }
                else if (slot.species == unownSpecies && method == ClassicWildMethod::MethodK)
                {
                    // RuinsOfAlph4.GetEntranceForm on the call after the IVs: ! or ?
                    draw.drawnForm = static_cast<int>(26 + ((advanceSeed(seed) >> 16) & 1));
                }
                return true;
            }
            return false;
        }

        /**
         * PKHeX GenerateMethodH.SetRandomUnown: FireRed/LeafGreen's Tanoby Chambers. No nature roll;
         * the level call is made and ignored (the chambers' slots have one level), and the PID --
         * high half FIRST, unlike every other Method 1 relative -- is redrawn until its letter is the
         * slot's.
         */
        bool drawClassicWildUnown(const ClassicWildSlot &slot, ClassicWildDraw &draw)
        {
            uint32_t seed = Utils::rand32();
            for (uint32_t attemptIndex = 0; attemptIndex < CLASSIC_WILD_ATTEMPT_LIMIT; ++attemptIndex)
            {
                if (regularSlotFromRoll(nextHigh16(seed) % 100) != slot.slotNumber)
                {
                    continue;
                }
                nextHigh16(seed);
                uint32_t candidatePID = 0;
                do
                {
                    const uint32_t highHalf = nextHigh16(seed);
                    const uint32_t lowHalf = nextHigh16(seed);
                    candidatePID = (highHalf << 16) | lowHalf;
                }
                while (Pokemon::unownFormFromPID(candidatePID) != slot.form);
                const uint32_t firstIVs = nextHigh16(seed) & 0x7FFF;
                const uint32_t secondIVs = nextHigh16(seed) & 0x7FFF;
                draw.drawnPID = candidatePID;
                draw.drawnIV32 = (secondIVs << 15) | firstIVs;
                draw.metLevel = slot.levelMin;
                draw.drawnForm = -1;
                return true;
            }
            return false;
        }

        /// The met location of each of Sinnoh's 21 honey trees (PKHeX EncounterArea4.LocationID_HoneyTree).
        constexpr uint8_t HONEY_TREE_LOCATIONS[21] = {20, 20, 21, 22, 23, 24, 25, 25, 26, 27, 27, 28, 29, 30, 33, 36, 37, 47, 48, 49, 58};

        /**
         * Can this trainer meet Munchlax at a honey tree here? Only the three or four trees the
         * trainer's ids pick can hold it (PKHeX HoneyTreeUtil.CalculateMunchlaxTrees: each byte of the
         * big-endian ID32 mod 21, a repeat bumped to the next tree).
         */
        bool isMunchlaxTree(uint32_t trainerID32, uint8_t location)
        {
            constexpr uint8_t honeyTreeCount = 21;
            uint8_t trees[4] = {static_cast<uint8_t>((trainerID32 >> 24) % honeyTreeCount), static_cast<uint8_t>(((trainerID32 >> 16) & 0xFF) % honeyTreeCount), static_cast<uint8_t>(((trainerID32 >> 8) & 0xFF) % honeyTreeCount), static_cast<uint8_t>((trainerID32 & 0xFF) % honeyTreeCount)};
            for (int treeIndex = 1; treeIndex < 4; ++treeIndex)
            {
                for (int earlierIndex = 0; earlierIndex < treeIndex; ++earlierIndex)
                {
                    if (trees[treeIndex] != trees[earlierIndex])
                    {
                        continue;
                    }
                    trees[treeIndex] = static_cast<uint8_t>((trees[treeIndex] + 1) % honeyTreeCount);
                }
            }
            for (uint8_t tree : trees)
            {
                if (HONEY_TREE_LOCATIONS[tree] == location)
                {
                    return true;
                }
            }
            return false;
        }

        /// Can this trainer have met this slot's Pokemon at all? Every slot but a honey tree's Munchlax.
        bool isSlotOpenToTrainer(const ClassicWildSlot &slot, Enums::GameVersion group, uint32_t trainerID32)
        {
            constexpr uint16_t munchlaxSpecies = 446;
            const bool honeyTree = generationOf(group) == 4 && slot.slotType == ENCOUNTER_SLOT4_HONEY_TREE;
            return !(honeyTree && slot.species == munchlaxSpecies && !isMunchlaxTree(trainerID32, slot.location));
        }

        /// The slots a wild row of a Gen 3/4 group was merged from, in the game it is placed in.
        std::vector<const ClassicWildSlot *> classicWildSlotsFor(const EncounterRow &row, uint16_t metSpecies, uint16_t metLocation, Enums::GameVersion version, Enums::GameVersion group)
        {
            std::vector<const ClassicWildSlot *> slots;
            const ClassicWildSlotTable *slotTable = getClassicWildSlotTable(group);
            const uint8_t versionBit = encounterVersionBit(version);
            if (slotTable == nullptr || row.kind != ENCOUNTER_KIND_WILD || versionBit == 0)
            {
                return slots;
            }
            const ClassicWildSlot *tableEnd = slotTable->slots + slotTable->slotCount;
            const ClassicWildSlot *firstOfSpecies = std::lower_bound(slotTable->slots, tableEnd, metSpecies, [](const ClassicWildSlot &slot, uint16_t speciesId) { return slot.species < speciesId; });
            for (const ClassicWildSlot *slot = firstOfSpecies; slot != tableEnd && slot->species == metSpecies; ++slot)
            {
                if (slot->location == metLocation && slot->form == row.form && (slot->versions & versionBit) != 0)
                {
                    slots.push_back(slot);
                }
            }
            return slots;
        }

        /// The slots of `encounter` this trainer can draw from.
        std::vector<const ClassicWildSlot *> openClassicWildSlots(const CreatableEncounter &encounter, Enums::GameVersion group, uint32_t trainerID32)
        {
            std::vector<const ClassicWildSlot *> slots = classicWildSlotsFor(*encounter.row, encounter.metSpecies, encounter.metLocation, encounter.version, group);
            slots.erase(std::remove_if(slots.begin(), slots.end(), [group, trainerID32](const ClassicWildSlot *slot) { return !isSlotOpenToTrainer(*slot, group, trainerID32); }), slots.end());
            return slots;
        }

        /// Write a Gen 3/4 PID and IV32 the RNG drew, with what the PID decides: the stored gender
        /// (Gen 4) and the ability slot.
        void applyClassicSpread(Pokemon::Pokemon &pokemon, uint32_t newPID, uint32_t ivValue, uint8_t genderRatio)
        {
            pokemon.setPID(newPID);
            applyIV32(pokemon, ivValue);
            // Gen 4 stores the gender beside the PID; the PID already gives it, so this only writes
            // the stored bits. Gen 3 reads it off the PID, and its setter would draw a new PID.
            if (!Enums::isGen3Group(pokemon.getGameGroup()))
            {
                pokemon.setGender(Pokemon::genderFromPID(newPID, genderRatio));
            }
            // The ability slot is the PID's low bit; setting the slot the PID already names writes
            // the ability (Gen 4) or the slot bit (Gen 3) without touching the PID.
            if (pokemon.hasAbility())
            {
                pokemon.setAbilityNumber(static_cast<uint8_t>((newPID & 1) + 1));
            }
        }

        void applyClassicPID(Pokemon::Pokemon &pokemon, const CreatableEncounter &encounter, uint8_t genderRatio)
        {
            const EncounterRow &row = *encounter.row;
            uint32_t newPID = 0;
            uint32_t ivValue = 0;
            if (!generateMethod1(row, pokemon.id32(), genderRatio, newPID, ivValue))
            {
                Utils::logErrorToFile("applyCreatableEncounter: no Method 1 spread meets the encounter; the creator's PID is kept");
                return;
            }
            applyClassicSpread(pokemon, newPID, ivValue, genderRatio);
        }

        /// The Wurmple line the picked species needs from its PID, or -1 (PIDSearch's rule, but only
        /// for the four evolved species: a Wurmple may carry either).
        int wurmpleLineFor(uint16_t speciesId)
        {
            constexpr uint16_t wurmpleSpecies = 265;
            return speciesId == wurmpleSpecies ? -1 : Pokemon::wurmpleEvolutionToHold(speciesId, 0);
        }

        // ---- Sword/Shield's overworld: PKHeX Overworld8RNG -----------------------------------------
        //
        // An overworld Pokemon's encryption constant, PID, IVs and size come from one Xoroshiro128+
        // seeded with 32 bits, and PKHeX recovers those 32 bits from the encryption constant alone
        // (Overworld8RNG.GetOriginalSeed) and replays them. The creator draws a seed the same way.

        /// What one Overworld8 seed decides.
        struct Overworld8Draw
        {
            uint32_t encryptionConstant = 0;
            uint32_t drawnPID = 0;
            uint32_t drawnIV32 = 0;
            uint8_t heightScalar = 0;
            uint8_t weightScalar = 0;
        };

        /**
         * Overworld8RNG.TryApplyFromSeed, redrawn until the result is what the row asks: shiny only
         * when forced, the row's guaranteed-31 count (ApplyDetails' flawless; the wild slots have
         * none -- Overworld8 only allows 2 or 3 at a slot's top level, and 0 always), and the
         * Wurmple line a Silcoon/Beautifly/Cascoon/Dustox met as Wurmple needs from the constant.
         * A seed whose first draw is rejected is skipped too: PKHeX would rebuild a different seed
         * from that constant.
         */
        bool drawOverworld8(uint32_t trainerID32, int flawlessCount, bool wantShiny, int wantWurmpleEvolution, Overworld8Draw &draw)
        {
            constexpr uint32_t overworldAttemptLimit = 5000000;
            constexpr uint32_t ivUnset = 0xFF;
            constexpr uint32_t rareThreshold = 16; // Overworld8RNG.GetRareType: under 16 is shiny
            const uint32_t trainerXor = (trainerID32 >> 16) ^ (trainerID32 & 0xFFFF);
            for (uint32_t attemptIndex = 0; attemptIndex < overworldAttemptLimit; ++attemptIndex)
            {
                const uint32_t seed = Utils::rand32();
                Xoroshiro128Plus xoroshiro(seed);
                const uint32_t encryptionConstant = static_cast<uint32_t>(xoroshiro.nextBelow(0xFFFFFFFFULL));
                if (encryptionConstant - static_cast<uint32_t>(Xoroshiro128Plus::XOROSHIRO_CONSTANT) != seed)
                {
                    continue;
                }
                const uint32_t candidatePID = static_cast<uint32_t>(xoroshiro.nextBelow(0xFFFFFFFFULL));
                const bool shiny = (trainerXor ^ (candidatePID >> 16) ^ (candidatePID & 0xFFFF)) < rareThreshold;
                if (shiny != wantShiny)
                {
                    continue;
                }
                if (wantWurmpleEvolution >= 0 && Pokemon::wurmpleEvolutionFromPID(encryptionConstant) != wantWurmpleEvolution)
                {
                    continue;
                }
                // HP, ATK, DEF, SPA, SPD, SPE -- the order the game draws them in.
                uint32_t individualValues[6] = {ivUnset, ivUnset, ivUnset, ivUnset, ivUnset, ivUnset};
                for (int flawlessIndex = 0; flawlessIndex < flawlessCount; ++flawlessIndex)
                {
                    uint32_t statIndex = 0;
                    do
                    {
                        statIndex = static_cast<uint32_t>(xoroshiro.nextBelow(6));
                    }
                    while (individualValues[statIndex] != ivUnset);
                    individualValues[statIndex] = 31;
                }
                for (uint32_t &individualValue : individualValues)
                {
                    if (individualValue == ivUnset)
                    {
                        individualValue = static_cast<uint32_t>(xoroshiro.nextBelow(32));
                    }
                }
                draw.encryptionConstant = encryptionConstant;
                draw.drawnPID = candidatePID;
                // IV32 keeps Speed in the middle: HP, ATK, DEF, SPE, SPA, SPD.
                draw.drawnIV32 = individualValues[0] | (individualValues[1] << 5) | (individualValues[2] << 10) | (individualValues[5] << 15) | (individualValues[3] << 20) | (individualValues[4] << 25);
                draw.heightScalar = static_cast<uint8_t>(xoroshiro.nextBelow(0x81) + xoroshiro.nextBelow(0x80));
                draw.weightScalar = static_cast<uint8_t>(xoroshiro.nextBelow(0x81) + xoroshiro.nextBelow(0x80));
                return true;
            }
            return false;
        }

        /// Write an Overworld8 draw over the Pokemon. False, having written nothing, when no seed met
        /// the row within the attempt limit.
        bool applyOverworld8(Pokemon::Pokemon &pokemon, const EncounterRow &row)
        {
            Overworld8Draw draw;
            const bool wantShiny = row.shiny == ENCOUNTER_SHINY_ALWAYS;
            if (!drawOverworld8(pokemon.id32(), row.flawlessIVs, wantShiny, wurmpleLineFor(pokemon.speciesID()), draw))
            {
                Utils::logErrorToFile("applyCreatableEncounter: no Overworld8 seed meets the encounter; drawing without one");
                return false;
            }
            pokemon.setEncryptionConstant(draw.encryptionConstant);
            pokemon.setPID(draw.drawnPID);
            applyIV32(pokemon, draw.drawnIV32);
            pokemon.setSizeScalars(draw.heightScalar, draw.weightScalar);
            return true;
        }

        // ---- Legends: Arceus: Overworld8a, the starting moves and their mastery -------------------
        //
        // PKHeX does not REQUIRE a Legends: Arceus Pokemon's seed (TryGetSeed answers Success or
        // Ignore, never Invalid), so the draw below is fidelity: PKHeX then shows the Xoroshiro
        // correlation, and gender, nature, ability, IVs and size agree with it. What it does require
        // is the moves: the four the learnset reaches at the met level (an Alpha's own move first),
        // mastered where the met level reaches their mastery level (IsForcedMasteryCorrect), the
        // move slots filled as far as that moveset goes (LegendsArceusVerifier.CheckLearnset), the
        // Alpha move from the move shop, and the static encounters' fixed moves and sizes.

        using MoveSlots = std::array<uint16_t, 4>;

        bool slotsContain(const MoveSlots &moves, uint16_t moveId)
        {
            return std::find(moves.begin(), moves.end(), moveId) != moves.end();
        }

        int filledSlotCount(const MoveSlots &moves)
        {
            const auto firstEmpty = std::find(moves.begin(), moves.end(), static_cast<uint16_t>(0));
            return static_cast<int>(firstEmpty - moves.begin());
        }

        /// Learnset.AddMoveShiftLater: a fifth move overwrites the oldest, as learning one does.
        void addMoveShiftLater(MoveSlots &moves, int &moveCounter, uint16_t moveId)
        {
            if (!slotsContain(moves, moveId))
            {
                moves[static_cast<size_t>(moveCounter++) & 3] = moveId;
            }
        }

        /// Learnset.RectifyOrderShift: put the overwritten slots back in learned order.
        void rectifyOrderShift(MoveSlots &moves, int moveCounter)
        {
            if (moveCounter <= 4)
            {
                return;
            }
            const int rotation = moveCounter & 3;
            for (int rotationIndex = 0; rotationIndex < rotation; ++rotationIndex)
            {
                std::rotate(moves.begin(), moves.begin() + 1, moves.end());
            }
        }

        /// Learnset.SetEncounterMoves: every level-up move up to `level`, the last four kept.
        void setEncounterMoves(const Pokemon::Moveset8LA &learnset, uint8_t level, MoveSlots &moves, int moveCounter)
        {
            for (uint16_t entryIndex = 0; entryIndex < learnset.levelUpCount; ++entryIndex)
            {
                const Pokemon::LevelledMove8LA &entry = learnset.levelUpMoves[entryIndex];
                if (entry.level < 1)
                {
                    continue; // an evolution or reminder-only move
                }
                if (entry.level > level)
                {
                    break;
                }
                addMoveShiftLater(moves, moveCounter, entry.move);
            }
            rectifyOrderShift(moves, moveCounter);
        }

        /// Learnset.SetEncounterMovesBackwards: from `level` down, after the moves already placed
        /// (an Alpha's move), the moves of one level in their listed order.
        void setEncounterMovesBackwards(const Pokemon::Moveset8LA &learnset, uint8_t level, MoveSlots &moves, int moveCounter)
        {
            int lastIndex = -1;
            for (int entryIndex = static_cast<int>(learnset.levelUpCount) - 1; entryIndex >= 0; --entryIndex)
            {
                if (learnset.levelUpMoves[entryIndex].level <= level)
                {
                    lastIndex = entryIndex;
                    break;
                }
            }
            while (lastIndex != -1)
            {
                int firstIndex = lastIndex;
                while (firstIndex != 0 && learnset.levelUpMoves[firstIndex].level == learnset.levelUpMoves[firstIndex - 1].level)
                {
                    --firstIndex;
                }
                for (int entryIndex = firstIndex; entryIndex <= lastIndex; ++entryIndex)
                {
                    const Pokemon::LevelledMove8LA &entry = learnset.levelUpMoves[entryIndex];
                    if (slotsContain(moves, entry.move))
                    {
                        continue;
                    }
                    if (entry.level == 0)
                    {
                        break; // not a level-up move
                    }
                    moves[static_cast<size_t>(moveCounter++)] = entry.move;
                    if (moveCounter == 4)
                    {
                        return;
                    }
                }
                lastIndex = firstIndex - 1;
            }
        }

        /// Learnset.SetLevelUpMoves: the moves learned from `startLevel` through `endLevel`.
        void setLevelUpMoves(const Pokemon::Moveset8LA &learnset, uint8_t startLevel, uint8_t endLevel, MoveSlots &moves, int moveCounter)
        {
            for (uint16_t entryIndex = 0; entryIndex < learnset.levelUpCount; ++entryIndex)
            {
                const Pokemon::LevelledMove8LA &entry = learnset.levelUpMoves[entryIndex];
                if (entry.level >= startLevel && entry.level <= endLevel)
                {
                    addMoveShiftLater(moves, moveCounter, entry.move);
                }
            }
            rectifyOrderShift(moves, moveCounter);
        }

        /// Learnset.SetEvolutionMoves: the level-0 moves at the head of an evolution's learnset.
        void setEvolutionMoves(const Pokemon::Moveset8LA &learnset, MoveSlots &moves, int moveCounter)
        {
            for (uint16_t entryIndex = 0; entryIndex < learnset.levelUpCount; ++entryIndex)
            {
                if (learnset.levelUpMoves[entryIndex].level != 0)
                {
                    break;
                }
                addMoveShiftLater(moves, moveCounter, learnset.levelUpMoves[entryIndex].move);
            }
            rectifyOrderShift(moves, moveCounter);
        }

        /// Learnset.TryGetLevelLearnMove: the level of the move's first entry.
        bool firstLevelOf(const Pokemon::LevelledMove8LA *entries, uint16_t entryCount, uint16_t moveId, uint8_t &level)
        {
            for (uint16_t entryIndex = 0; entryIndex < entryCount; ++entryIndex)
            {
                if (entries[entryIndex].move == moveId)
                {
                    level = entries[entryIndex].level;
                    return true;
                }
            }
            return false;
        }

        int moveShopIndexOf(uint16_t moveId)
        {
            for (size_t recordIndex = 0; recordIndex < Pokemon::MOVE_SHOP_COUNT_8LA; ++recordIndex)
            {
                if (Pokemon::MOVE_SHOP_MOVES_8LA[recordIndex] == moveId)
                {
                    return static_cast<int>(recordIndex);
                }
            }
            return -1;
        }

        /// The static's own fixed values, or nullptr for a slot.
        const LegendsArceusStatic *findLegendsArceusStatic(const EncounterRow &row)
        {
            if (row.kind != ENCOUNTER_KIND_STATIC && row.kind != ENCOUNTER_KIND_GIFT)
            {
                return nullptr;
            }
            uint32_t staticCount = 0;
            const LegendsArceusStatic *statics = getLegendsArceusStatics(staticCount);
            for (uint32_t staticIndex = 0; staticIndex < staticCount; ++staticIndex)
            {
                const LegendsArceusStatic &candidate = statics[staticIndex];
                if (candidate.species == row.species && candidate.form == row.form && candidate.location == row.location && candidate.levelMin == row.levelMin)
                {
                    return &candidate;
                }
            }
            return nullptr;
        }

        uint64_t randomSeed64()
        {
            return (static_cast<uint64_t>(Utils::rand32()) << 32) | Utils::rand32();
        }

        /**
         * Can PKHeX rebuild this entity seed from the constant and the PID it gives? Its solver
         * (XoroMachineSkip) takes the first draw as the constant and the third as the PID, so a draw
         * NextInt rejected, or a PID the shiny rule then changed, would hide the seed. Such seeds are
         * still legal -- PKHeX only reports no correlation -- but the creator prefers the others.
         */
        bool isRecoverableEntitySeed(uint64_t entitySeed, uint32_t trainerID32)
        {
            Xoroshiro128Plus xoroshiro(entitySeed);
            for (int drawIndex = 0; drawIndex < 3; ++drawIndex)
            {
                const uint32_t drawnValue = static_cast<uint32_t>(xoroshiro.next());
                if (drawnValue == 0xFFFFFFFFu)
                {
                    return false;
                }
                if (drawIndex == 2)
                {
                    const uint32_t component = drawnValue ^ trainerID32;
                    return ((component ^ (component >> 16)) & 0xFFFF) >= 16;
                }
            }
            return false;
        }

        void applyLegendsArceusEncounter(Pokemon::Pokemon8LA &pokemon, const CreatableEncounter &encounter)
        {
            constexpr int seedAttemptLimit = 64;
            constexpr int genderAttemptLimit = 4096;
            const EncounterRow &row = *encounter.row;
            const uint16_t metSpecies = encounter.metSpecies;
            const uint8_t metForm = row.form == ENCOUNTER_FORM_ANY ? pokemon.form() : row.form;
            const LegendsArceusStatic *staticDetail = findLegendsArceusStatic(row);
            const bool alpha = (row.flags & ENCOUNTER_FLAG_ALPHA) != 0;
            const bool forceShiny = row.shiny == ENCOUNTER_SHINY_ALWAYS;

            Overworld8LAParameters parameters;
            parameters.flawlessIVs = row.flawlessIVs;
            parameters.alpha = alpha;
            parameters.forceShiny = forceShiny;
            // A fixed gender stands in for the ratio, as PKHeX's GetParams does.
            if (row.gender == 0)
            {
                parameters.genderRatio = 0;
            }
            else if (row.gender == 1)
            {
                parameters.genderRatio = 254;
            }
            else
            {
                parameters.genderRatio = Pokemon::getGenderRatio(metSpecies, metForm, Enums::GameVersion::PLA);
            }

            // The gender is drawn against the species it was met as, but the species it is now may
            // only be one: a Gallade met as Kirlia is male, a Froslass met as Snorunt female, and
            // Basculegion keeps its gender in the form's low bit. Draw until the two agree.
            const uint8_t currentGenderRatio = Pokemon::getGenderRatio(pokemon.speciesID(), pokemon.form(), Enums::GameVersion::PLA);
            int requiredGender = -1;
            if (Pokemon::isFormGenderSpecific(pokemon.speciesID()))
            {
                requiredGender = pokemon.form() & 1;
            }
            else if (currentGenderRatio == 0)
            {
                requiredGender = 0;
            }
            else if (currentGenderRatio == 254)
            {
                requiredGender = 1;
            }
            else if (currentGenderRatio == 255)
            {
                requiredGender = 2;
            }

            // Overworld8aRNG.ApplyDetails: the group seed gives the slot seed and then the Alpha seed;
            // the slot seed gives the slot roll and then the entity seed.
            uint64_t entitySeed = 0;
            uint64_t alphaSeed = 0;
            Overworld8LAEntity entity;
            for (int attemptIndex = 0; attemptIndex < genderAttemptLimit; ++attemptIndex)
            {
                Xoroshiro128Plus groupRandom(randomSeed64());
                Xoroshiro128Plus slotRandom(groupRandom.next());
                slotRandom.next();
                entitySeed = slotRandom.next();
                alphaSeed = groupRandom.next();
                entity = drawOverworld8LAEntity(entitySeed, pokemon.id32(), parameters);
                const bool genderFits = requiredGender < 0 || entity.gender == requiredGender;
                const bool recoverable = forceShiny || isRecoverableEntitySeed(entitySeed, pokemon.id32());
                if (genderFits && (recoverable || attemptIndex >= seedAttemptLimit))
                {
                    break;
                }
            }

            // Method Fixed statics take their constant from the game's global RNG instead.
            pokemon.setEncryptionConstant(staticDetail != nullptr && staticDetail->globalSeedConstant != 0 ? Utils::rand32() : entity.encryptionConstant);
            pokemon.setPID(entity.drawnPID);
            applyIV32(pokemon, entity.drawnIV32);
            const Pokemon::AbilitySlots abilities = Pokemon::getAbilitySlots(pokemon.speciesID(), pokemon.form(), Enums::GameVersion::PLA);
            pokemon.setAbility(abilities.slot[entity.abilityIndex]);
            pokemon.setAbilityNumber(static_cast<uint8_t>(1u << entity.abilityIndex));
            pokemon.setGender(entity.gender);
            pokemon.setNature(entity.nature);
            pokemon.setStatNature(entity.nature);
            const uint8_t heightScalar = staticDetail != nullptr && staticDetail->heightScalar != 0 ? staticDetail->heightScalar : entity.heightScalar;
            const uint8_t weightScalar = staticDetail != nullptr && staticDetail->weightScalar != 0 ? staticDetail->weightScalar : entity.weightScalar;
            pokemon.setSizeScalars(heightScalar, weightScalar);

            // The starting moves, from the species it was met as.
            const Pokemon::Moveset8LA metLearnset = Pokemon::getMoveset8LA(metSpecies, metForm);
            const Pokemon::Moveset8LA currentLearnset = Pokemon::getMoveset8LA(pokemon.speciesID(), pokemon.form());
            const uint8_t metLevel = pokemon.metLevel();
            MoveSlots moves = {0, 0, 0, 0};
            uint16_t alphaMove = 0;
            const bool staticMoves = staticDetail != nullptr && staticDetail->moves[0] != 0;
            if (staticMoves)
            {
                std::copy(staticDetail->moves, staticDetail->moves + 4, moves.begin());
                if (alpha)
                {
                    alphaMove = moves[0]; // EncounterStatic8a.LoadInitialMoveset
                }
            }
            else
            {
                if (alpha && (row.flags & ENCOUNTER_FLAG_ALPHA_NO_MOVE) == 0)
                {
                    // One the met species' shop offers -- and, should it have evolved since, one the
                    // current species' shop offers too, since PKHeX checks the Alpha move against that.
                    for (int attemptIndex = 0; attemptIndex < seedAttemptLimit && alphaMove == 0; ++attemptIndex)
                    {
                        const uint16_t candidateMove = alphaMoveFromSeed8LA(alphaSeed, metSpecies, metForm);
                        const int recordIndex = moveShopIndexOf(candidateMove);
                        if (candidateMove != 0 && recordIndex >= 0 && ((currentLearnset.moveShopBits >> recordIndex) & 1) != 0)
                        {
                            alphaMove = candidateMove;
                        }
                        alphaSeed = randomSeed64();
                    }
                }
                if (alphaMove != 0)
                {
                    moves[0] = alphaMove;
                    setEncounterMovesBackwards(metLearnset, metLevel, moves, 1);
                }
                else
                {
                    setEncounterMoves(metLearnset, metLevel, moves, 0);
                }
            }
            const MoveSlots startingMoves = moves;

            // LoadBareMinimumMoveset: short of four, the moves learned since, then evolution moves.
            if (filledSlotCount(moves) < 4 && pokemon.level() > metLevel)
            {
                setLevelUpMoves(metLearnset, metLevel, pokemon.level(), moves, filledSlotCount(moves));
            }
            if (filledSlotCount(moves) < 4 && pokemon.speciesID() != metSpecies)
            {
                EncounterCandidate chain[Pokemon::EVO_MAX_CHAIN];
                const int chainLength = buildEncounterChain(Enums::GameVersion::PLA, pokemon.speciesID(), pokemon.form(), chain, Pokemon::EVO_MAX_CHAIN);
                for (int chainIndex = 0; chainIndex < chainLength && filledSlotCount(moves) < 4; ++chainIndex)
                {
                    if (chain[chainIndex].species == metSpecies)
                    {
                        break;
                    }
                    setEvolutionMoves(Pokemon::getMoveset8LA(chain[chainIndex].species, chain[chainIndex].form), moves, filledSlotCount(moves));
                }
            }
            for (int slotIndex = 0; slotIndex < 4; ++slotIndex)
            {
                pokemon.setMove(slotIndex, moves[static_cast<size_t>(slotIndex)]);
                pokemon.setMovePP(slotIndex, moves[static_cast<size_t>(slotIndex)] != 0 ? Names::getMoveBasePP(moves[static_cast<size_t>(slotIndex)], Enums::GameVersion::PLA) : 0);
                pokemon.setMovePPUps(slotIndex, 0);
            }
            pokemon.setAlphaMove(alphaMove);

            // MoveShopRecordApplicator.SetEncounterMasteryFlags: a starting move the shop offers is
            // mastered when the met level reaches its mastery level, or when it has none; so is the
            // Alpha move.
            for (uint16_t moveId : startingMoves)
            {
                const int recordIndex = moveShopIndexOf(moveId);
                if (moveId == 0 || recordIndex < 0 || ((currentLearnset.moveShopBits >> recordIndex) & 1) == 0)
                {
                    continue;
                }
                uint8_t masteryLevel = 0;
                if (!firstLevelOf(metLearnset.masteryMoves, metLearnset.masteryCount, moveId, masteryLevel) || metLevel >= masteryLevel)
                {
                    pokemon.setMoveShopMastered(static_cast<size_t>(recordIndex), true);
                }
            }
            if (alphaMove != 0 && moveShopIndexOf(alphaMove) >= 0)
            {
                pokemon.setMoveShopMastered(static_cast<size_t>(moveShopIndexOf(alphaMove)), true);
            }
        }

        /**
         * Pick one of the slots a Gen 3/4 wild row was merged from -- at random among those open to
         * this trainer -- and draw the Pokemon from it. nullptr, with a logged error, when there is
         * no slot or no draw within the attempt limit; the caller then falls back to Method 1.
         */
        const ClassicWildSlot *drawFromClassicWildSlot(const Pokemon::Pokemon &pokemon, const CreatableEncounter &encounter, Enums::GameVersion group, ClassicWildDraw &draw)
        {
            constexpr uint16_t unownSpecies = 201;
            const std::vector<const ClassicWildSlot *> slots = openClassicWildSlots(encounter, group, pokemon.id32());
            if (slots.empty())
            {
                Utils::logErrorToFile("applyCreatableEncounter: no wild slot behind the encounter row; falling back to Method 1");
                return nullptr;
            }
            const ClassicWildSlot &slot = *slots[Utils::rand32() % slots.size()];
            const ClassicWildMethod method = classicWildMethodOf(group);
            const bool drawn = method == ClassicWildMethod::MethodH && slot.species == unownSpecies ? drawClassicWildUnown(slot, draw) : drawClassicWildRegular(method, slot, pokemon.id32(), wurmpleLineFor(pokemon.speciesID()), draw);
            if (!drawn)
            {
                Utils::logErrorToFile("applyCreatableEncounter: no Method H/J/K draw within the attempt limit; falling back to Method 1");
                return nullptr;
            }
            Utils::logEventToFile("CREATE wild slot type=" + std::to_string(slot.slotType) + " number=" + std::to_string(slot.slotNumber) + " location=" + std::to_string(slot.location) + " metLevel=" + std::to_string(draw.metLevel));
            return &slot;
        }

        void applyGeneration5PID(Pokemon::Pokemon &pokemon, const CreatableEncounter &encounter, uint8_t genderRatio)
        {
            const EncounterRow &row = *encounter.row;
            const uint32_t trainerID32 = pokemon.id32();
            Pokemon::PIDRequirements requirements;
            requirements.trainerID32 = trainerID32;
            requirements.shinyThreshold = 8;
            requirements.wantShiny = row.shiny == ENCOUNTER_SHINY_ALWAYS ? 1 : 0;
            requirements.genderRatio = genderRatio;
            requirements.wantGender = row.gender != ENCOUNTER_GENDER_ANY ? row.gender : pokemon.gender();
            requirements.abilityBitIndex = 16;
            requirements.wantAbilityBit = pokemon.abilityNumber() == 2 ? 1 : 0;
            requirements.wantWurmpleEvolution = wurmpleLineFor(pokemon.speciesID());
            // A wild Gen 5 PID ties its top bit to the trainer's ids (PKHeX MonochromeRNG, `wild`).
            if (row.kind == ENCOUNTER_KIND_WILD)
            {
                requirements.wantCorrelationBit = static_cast<int>(((trainerID32 >> 16) ^ trainerID32) & 1);
            }
            uint32_t newPID = 0;
            if (!Pokemon::findPID(requirements, newPID))
            {
                Utils::logErrorToFile("applyCreatableEncounter: no Gen 5 PID meets the encounter; the creator's PID is kept");
                return;
            }
            pokemon.setPID(newPID);
            pokemon.setGender(static_cast<uint8_t>(requirements.wantGender));
        }
    }

    std::vector<CreatableEncounter> listCreatableEncounters(Enums::GameVersion group, uint16_t species, Enums::GameVersion saveVersion, uint32_t trainerID32)
    {
        std::vector<CreatableEncounter> encounters;
        const EncounterTable *table = getEncounterTable(group);
        if (table == nullptr || species == 0)
        {
            return encounters;
        }
        EncounterCandidate chain[Pokemon::EVO_MAX_CHAIN + 1];
        const int chainLength = buildEncounterChain(group, species, 0, chain, Pokemon::EVO_MAX_CHAIN + 1);
        for (int chainIndex = 0; chainIndex < chainLength; ++chainIndex)
        {
            const EncounterCandidate &candidate = chain[chainIndex];
            if (candidate.species + 1 >= table->speciesIndexLength)
            {
                continue;
            }
            const bool formFree = Pokemon::isFormChangeable(candidate.species);
            for (uint16_t rowIndex = table->speciesIndex[candidate.species]; rowIndex < table->speciesIndex[candidate.species + 1]; ++rowIndex)
            {
                const EncounterRow &row = table->rows[rowIndex];
                if (!isCreatable(row))
                {
                    continue;
                }
                // The picked species' own rows come in every form (an Alolan Vulpix is still a
                // Vulpix); an ancestor's only in the form the chain reached it by.
                const bool ownRow = chainIndex == 0;
                if (!ownRow && !(row.form == ENCOUNTER_FORM_ANY || row.form == candidate.form || formFree))
                {
                    continue;
                }
                CreatableEncounter encounter;
                encounter.row = &row;
                encounter.metSpecies = candidate.species;
                encounter.targetForm = ownRow ? row.form : ENCOUNTER_FORM_ANY;
                encounter.version = versionFor(row, group, saveVersion);
                if (encounter.version == Enums::GameVersion::Invalid)
                {
                    continue;
                }
                encounter.metLocation = concreteLocation(row, encounter.version);
                encounter.levelFloor = candidate.levelFloor;
                encounter.fidelity = fidelityOf(row, group, candidate.species);
                // A Gen 3/4 wild row is drawn from one of the slots it was merged from. None open to
                // this trainer means it cannot have met it there at all (a honey tree whose Munchlax
                // its ids rule out); none in the table is unexpected, and is offered as unverified.
                if (getClassicWildSlotTable(group) != nullptr && row.kind == ENCOUNTER_KIND_WILD)
                {
                    if (classicWildSlotsFor(row, candidate.species, encounter.metLocation, encounter.version, group).empty())
                    {
                        encounter.fidelity = EncounterFidelity::RandomSeed;
                    }
                    else if (openClassicWildSlots(encounter, group, trainerID32).empty())
                    {
                        continue;
                    }
                }
                encounters.push_back(encounter);
            }
        }
        // The exactly reproduced ones first; within each, the species' own rows before its
        // ancestors' and the table's order, which is the game's.
        std::stable_sort(encounters.begin(), encounters.end(), [](const CreatableEncounter &left, const CreatableEncounter &right) { return left.fidelity < right.fidelity; });
        return encounters;
    }

    std::string creatableEncounterTitle(const CreatableEncounter &encounter, uint16_t pickedSpecies)
    {
        const char *placeName = Names::getMetLocationName(static_cast<uint8_t>(encounter.version), encounter.metLocation);
        // Red/Green/Blue/Yellow record no place at all, so their rows have none to name.
        std::string title = placeName != nullptr && placeName[0] != '\0' ? std::string(placeName) : encounter.metLocation == 0 ? std::string("장소 기록 없음") : "장소 " + std::to_string(encounter.metLocation);
        if (encounter.metSpecies != pickedSpecies)
        {
            title += " (" + std::string(Trainer::getSpeciesName(encounter.metSpecies)) + ")";
        }
        return title;
    }

    std::string creatableEncounterDetail(const CreatableEncounter &encounter)
    {
        const EncounterRow &row = *encounter.row;
        std::string detail = kindLabel(row.kind);
        detail += " · Lv." + std::to_string(row.levelMin);
        if (row.levelMax > row.levelMin)
        {
            detail += "-" + std::to_string(row.levelMax);
        }
        detail += " · " + Enums::getGameVersionDisplayName(encounter.version);
        if (row.shiny == ENCOUNTER_SHINY_NEVER)
        {
            detail += " · 이로치 불가";
        }
        else if (row.shiny == ENCOUNTER_SHINY_ALWAYS)
        {
            detail += " · 이로치 고정";
        }
        if (row.flawlessIVs != 0)
        {
            detail += " · " + std::to_string(row.flawlessIVs) + "V";
        }
        if ((row.flags & ENCOUNTER_FLAG_ALPHA) != 0)
        {
            detail += " · 우두머리";
        }
        if (encounter.fidelity == EncounterFidelity::RandomSeed)
        {
            detail += " · PKHeX 시드 검사 주의";
        }
        return detail;
    }

    void applyCreatableEncounter(Pokemon::Pokemon &pokemon, const CreatableEncounter &encounter)
    {
        if (encounter.row == nullptr)
        {
            return;
        }
        const EncounterRow &row = *encounter.row;
        const Enums::GameVersion group = pokemon.getGameGroup();
        const uint16_t species = pokemon.speciesID();
        if (encounter.targetForm != ENCOUNTER_FORM_ANY && encounter.targetForm != pokemon.form())
        {
            pokemon.setForm(encounter.targetForm);
            pokemon.setEncryptionConstant(Pokemon::correctEncryptionConstantForForm(species, encounter.targetForm, pokemon.encryptionConstant()));
        }
        // Meowstic, Indeedee, Basculegion and Oinkologne keep their gender in the form's low bit.
        // An encounter of one gender only decides the form (a female-only white-striped Basculin
        // can only become a female Basculegion); otherwise the form decides the gender.
        if (Pokemon::isFormGenderSpecific(species))
        {
            if (row.gender != ENCOUNTER_GENDER_ANY)
            {
                pokemon.setForm(Pokemon::genderLinkedForm(species, pokemon.form(), row.gender));
            }
            pokemon.setGender(static_cast<uint8_t>(pokemon.form() & 1));
        }
        const uint8_t form = pokemon.form();
        const uint8_t genderRatio = Pokemon::getGenderRatio(species, form, group);

        pokemon.setOriginGame(static_cast<uint8_t>(encounter.version));
        const int generation = generationOf(group);

        // A Gen 3/4 wild Pokemon is drawn first: the draw decides its met level along with its PID.
        ClassicWildDraw draw;
        const ClassicWildSlot *drawnSlot = nullptr;
        if ((generation == 3 || generation == 4) && row.kind == ENCOUNTER_KIND_WILD)
        {
            drawnSlot = drawFromClassicWildSlot(pokemon, encounter, group, draw);
        }

        // Level first (it rewrites EXP and the stats), then the met level: met at the drawn level or
        // the row's lowest, and old enough to have evolved when it is an ancestor's row. A row the
        // game records at met level 0 keeps that 0.
        const bool metLevelZero = (row.flags & ENCOUNTER_FLAG_MET_LEVEL_ZERO) != 0;
        const uint8_t encounterLevel = drawnSlot != nullptr ? draw.metLevel : row.levelMin;
        const uint8_t level = std::min<uint8_t>(100, std::max<uint8_t>(std::max<uint8_t>(encounterLevel, encounter.levelFloor), 1));
        pokemon.setLevel(level);
        // Of the Game Boy games only Crystal records where and at what level a Pokemon was caught;
        // a Gold or Silver Pokemon carrying that data would claim to be Crystal's.
        const bool versionRecordsMetData = generation != 2 || encounter.version == Enums::GameVersion::C;
        if (versionRecordsMetData)
        {
            pokemon.setMetLevel(metLevelZero ? 0 : encounterLevel);
            pokemon.setMetLocation(encounter.metLocation);
        }
        else
        {
            pokemon.setMetLevel(0);
            pokemon.setMetLocation(0);
        }
        pokemon.setFatefulEncounter((row.flags & ENCOUNTER_FLAG_FATEFUL) != 0);
        pokemon.setAlpha((row.flags & ENCOUNTER_FLAG_ALPHA) != 0);

        if (drawnSlot != nullptr)
        {
            // Nature, gender, shininess, ability and IVs all come out of the Method H/J/K draw.
            applyClassicSpread(pokemon, draw.drawnPID, draw.drawnIV32, genderRatio);
            if (draw.drawnForm >= 0)
            {
                pokemon.setForm(static_cast<uint8_t>(draw.drawnForm));
            }
        }
        else if (generation == 3 || generation == 4)
        {
            // Nature, gender, shininess, ability and IVs all come out of the Method 1 spread.
            applyClassicPID(pokemon, encounter, genderRatio);
        }
        else if (generation >= 5)
        {
            if (row.nature != ENCOUNTER_NATURE_ANY)
            {
                pokemon.setNature(row.nature);
                pokemon.setStatNature(row.nature);
            }
            if (generation == 5)
            {
                applyGeneration5PID(pokemon, encounter, genderRatio);
                guaranteeFlawlessIVs(pokemon, row.flawlessIVs);
            }
            else
            {
                if (row.gender != ENCOUNTER_GENDER_ANY)
                {
                    pokemon.setGender(row.gender);
                }
                // Sword/Shield's and Legends: Arceus's overworld: one seed gives the constant, PID,
                // IVs and size -- and in Legends: Arceus ability, gender and nature, before the moves.
                bool overworldDrawn = (row.flags & ENCOUNTER_FLAG_OVERWORLD_SEED) != 0 && applyOverworld8(pokemon, row);
                if (group == Enums::GameVersion::PLA)
                {
                    applyLegendsArceusEncounter(static_cast<Pokemon::Pokemon8LA &>(pokemon), encounter);
                    overworldDrawn = true;
                }
                if (!overworldDrawn)
                {
                    // From Gen 6 the PID decides shininess alone: a shiny-locked or random encounter
                    // is made non-shiny (PKHeX's generator does the same), a forced one shiny.
                    pokemon.setShiny(row.shiny == ENCOUNTER_SHINY_ALWAYS, pokemon.id32());
                    // A fresh encryption constant that is not the PID and keeps what the constant
                    // decides: the Wurmple line a Beautifly or Dustox met as Wurmple needs,
                    // Maushold's family.
                    Pokemon::rerollEncryptionConstant(pokemon);
                    guaranteeFlawlessIVs(pokemon, row.flawlessIVs);
                }
            }
        }

        // Scarlet/Violet: the Tera type it is met with is one of its own types, never overridden.
        if (pokemon.hasTeraType())
        {
            const Pokemon::TypePair types = Pokemon::getPokemonTypes(species, form, group);
            const bool secondType = types.type2 != types.type1 && types.type2 != 255 && (Utils::rand32() & 1) != 0;
            pokemon.setTeraTypeOriginal(secondType ? types.type2 : types.type1);
            pokemon.setTeraTypeOverride(Pokemon::TERA_TYPE_OVERRIDE_NONE);
        }

        // Gen 4 records what the player stood on; PKHeX requires the encounter's own tile.
        if (pokemon.hasGroundTile())
        {
            pokemon.setGroundTile(drawnSlot != nullptr ? drawnSlot->groundTile : row.groundTile);
        }

        // The ball LAST, as in the creator: HeartGold/SoulSilver write their second ball byte only
        // once origin, met location and fateful encounter say it applies. A Safari Zone or
        // Bug-Catching Contest slot fixes it where the merged row cannot.
        const uint8_t fixedBall = drawnSlot != nullptr && drawnSlot->fixedBall != 0 ? drawnSlot->fixedBall : row.fixedBall;
        pokemon.setBall(fixedBall != 0 ? fixedBall : pokemon.ball());
        pokemon.recalculateStats();
        pokemon.setStatHPCurrent(pokemon.statHPMax());
        pokemon.refreshChecksum();
    }
}
