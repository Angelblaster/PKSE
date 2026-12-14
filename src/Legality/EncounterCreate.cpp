#include <algorithm>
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
#include "Pokemon/PIDSearch.h"      // findPID -- the Gen 5 PID rules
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
            if ((row.flags & ENCOUNTER_FLAG_EGG) != 0)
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
                // Method 1 for the fixed encounters; a wild slot is Method H/J/K, which needs the slot
                // number the merged table does not keep. Gen 3 roamers carry truncated IVs.
                if (row.kind == ENCOUNTER_KIND_WILD || row.location == ENCOUNTER_LOCATION_ROAMER3 || row.location == pokewalkerLocation)
                {
                    return EncounterFidelity::RandomSeed;
                }
                return EncounterFidelity::Exact;
            }
            switch (group)
            {
            case Enums::GameVersion::SWSH:
                // Gifts may hold any seed; every other overworld Pokemon is Overworld8RNG's.
                return row.kind == ENCOUNTER_KIND_GIFT ? EncounterFidelity::Exact : EncounterFidelity::RandomSeed;
            case Enums::GameVersion::BDSP:
                // The two roamers are Roaming8bRNG's; the rest are not seed-checked.
                return (metSpecies == mespritSpecies || metSpecies == cresseliaSpecies) && row.kind == ENCOUNTER_KIND_STATIC ? EncounterFidelity::RandomSeed : EncounterFidelity::Exact;
            case Enums::GameVersion::PLA:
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

        bool isShinyClassic(uint32_t trainerID32, uint32_t pidValue)
        {
            constexpr uint32_t classicShinyThreshold = 8;
            return (((trainerID32 >> 16) ^ (trainerID32 & 0xFFFF)) ^ ((pidValue >> 16) ^ (pidValue & 0xFFFF))) < classicShinyThreshold;
        }

        /**
         * PKHeX EncounterStatic3/4.SetMethod1: from a random seed, two calls make the PID (low half
         * first) and the next two the IVs. Draws seeds until the spread meets what the encounter
         * fixes -- shininess, gender, nature -- exactly as PKHeX's generator does.
         */
        bool generateMethod1(const EncounterRow &row, uint32_t trainerID32, uint8_t genderRatio, uint32_t &pidValue, uint32_t &ivValue)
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
                pidValue = candidatePID;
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

        void applyClassicPID(Pokemon::Pokemon &pokemon, const CreatableEncounter &encounter, uint8_t genderRatio)
        {
            const EncounterRow &row = *encounter.row;
            const uint32_t trainerID32 = pokemon.id32();
            uint32_t pidValue = 0;
            uint32_t ivValue = 0;
            if (!generateMethod1(row, trainerID32, genderRatio, pidValue, ivValue))
            {
                Utils::logErrorToFile("applyCreatableEncounter: no Method 1 spread meets the encounter; the creator's PID is kept");
                return;
            }
            pokemon.setPID(pidValue);
            applyIV32(pokemon, ivValue);
            // Gen 4 stores the gender beside the PID; the PID already gives it, so this only writes
            // the stored bits. Gen 3 reads it off the PID, and its setter would draw a new PID.
            if (!Enums::isGen3Group(pokemon.getGameGroup()))
            {
                pokemon.setGender(Pokemon::genderFromPID(pidValue, genderRatio));
            }
            // The ability slot is the PID's low bit; setting the slot the PID already names writes
            // the ability (Gen 4) or the slot bit (Gen 3) without touching the PID.
            if (pokemon.hasAbility())
            {
                pokemon.setAbilityNumber(static_cast<uint8_t>((pidValue & 1) + 1));
            }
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
            requirements.wantWurmpleEvolution = -1;
            // A wild Gen 5 PID ties its top bit to the trainer's ids (PKHeX MonochromeRNG, `wild`).
            if (row.kind == ENCOUNTER_KIND_WILD)
            {
                requirements.wantCorrelationBit = static_cast<int>(((trainerID32 >> 16) ^ trainerID32) & 1);
            }
            uint32_t pidValue = 0;
            if (!Pokemon::findPID(requirements, pidValue))
            {
                Utils::logErrorToFile("applyCreatableEncounter: no Gen 5 PID meets the encounter; the creator's PID is kept");
                return;
            }
            pokemon.setPID(pidValue);
            pokemon.setGender(static_cast<uint8_t>(requirements.wantGender));
        }
    }

    std::vector<CreatableEncounter> listCreatableEncounters(Enums::GameVersion group, uint16_t species, Enums::GameVersion saveVersion)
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
        const uint8_t form = pokemon.form();
        const uint8_t genderRatio = Pokemon::getGenderRatio(species, form, group);

        pokemon.setOriginGame(static_cast<uint8_t>(encounter.version));

        // Level first (it rewrites EXP and the stats), then the met level: met at the row's lowest
        // level, and old enough to have evolved when it is an ancestor's row. A row the game records
        // at met level 0 keeps that 0.
        const bool metLevelZero = (row.flags & ENCOUNTER_FLAG_MET_LEVEL_ZERO) != 0;
        const uint8_t level = std::min<uint8_t>(100, std::max<uint8_t>(std::max<uint8_t>(row.levelMin, encounter.levelFloor), 1));
        pokemon.setLevel(level);
        // Of the Game Boy games only Crystal records where and at what level a Pokemon was caught;
        // a Gold or Silver Pokemon carrying that data would claim to be Crystal's.
        const bool versionRecordsMetData = generationOf(group) != 2 || encounter.version == Enums::GameVersion::C;
        if (versionRecordsMetData)
        {
            pokemon.setMetLevel(metLevelZero ? 0 : row.levelMin);
            pokemon.setMetLocation(encounter.metLocation);
        }
        else
        {
            pokemon.setMetLevel(0);
            pokemon.setMetLocation(0);
        }
        pokemon.setFatefulEncounter((row.flags & ENCOUNTER_FLAG_FATEFUL) != 0);
        pokemon.setAlpha((row.flags & ENCOUNTER_FLAG_ALPHA) != 0);

        const int generation = generationOf(group);
        if (generation == 3 || generation == 4)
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
            }
            else
            {
                if (row.gender != ENCOUNTER_GENDER_ANY)
                {
                    pokemon.setGender(row.gender);
                }
                // From Gen 6 the PID decides shininess alone: a shiny-locked or random encounter is
                // made non-shiny (PKHeX's generator does the same), a forced one shiny.
                pokemon.setShiny(row.shiny == ENCOUNTER_SHINY_ALWAYS, pokemon.id32());
                if (pokemon.encryptionConstant() == pokemon.pid())
                {
                    pokemon.setEncryptionConstant(Pokemon::correctEncryptionConstantForForm(species, form, Utils::rand32()));
                }
            }
            guaranteeFlawlessIVs(pokemon, row.flawlessIVs);
        }

        // Scarlet/Violet: the Tera type it is met with is one of its own types, never overridden.
        if (pokemon.hasTeraType())
        {
            const Pokemon::TypePair types = Pokemon::getPokemonTypes(species, form, group);
            const bool secondType = types.type2 != types.type1 && types.type2 != 255 && (Utils::rand32() & 1) != 0;
            pokemon.setTeraTypeOriginal(secondType ? types.type2 : types.type1);
            pokemon.setTeraTypeOverride(Pokemon::TERA_TYPE_OVERRIDE_NONE);
        }

        // The ball LAST, as in the creator: HeartGold/SoulSilver write their second ball byte only
        // once origin, met location and fateful encounter say it applies.
        pokemon.setBall(row.fixedBall != 0 ? row.fixedBall : pokemon.ball());
        pokemon.recalculateStats();
        pokemon.setStatHPCurrent(pokemon.statHPMax());
        pokemon.refreshChecksum();
    }
}
