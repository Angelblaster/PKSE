#include <string>

#include "Pokemon/PIDSearch.h"
#include "Enums/GameVersion.h"
#include "Pokemon/FormInfo.h"     // getGenderRatio, correctEncryptionConstantForForm
#include "Pokemon/Pokemon.h"
#include "Pokemon/Pokemon3FRLG.h" // unownFormFromPID
#include "Utils/HelperUtilities.h"
#include "Utils/Logger.h"

namespace Pokemon
{
    namespace
    {
        bool genderIsFixed(uint8_t genderRatio) { return genderRatio == 0 || genderRatio == 254 || genderRatio == 255; }

        /// The requirements the low half alone decides: the gender, and a Gen 3/4 ability bit.
        bool lowHalfFits(const PIDRequirements &requirements, uint32_t low)
        {
            if (requirements.wantGender >= 0 && !genderIsFixed(requirements.genderRatio) && genderFromPID(low, requirements.genderRatio) != requirements.wantGender)
                return false;
            if (requirements.wantAbilityBit >= 0 && requirements.abilityBitIndex >= 0 && requirements.abilityBitIndex < 16 && static_cast<int>((low >> requirements.abilityBitIndex) & 1) != requirements.wantAbilityBit)
                return false;
            return true;
        }

        /// The rest, on the whole PID: the nature, a Gen 5 ability bit and shininess.
        bool wholeFits(const PIDRequirements &requirements, uint32_t candidate)
        {
            if (requirements.wantNature >= 0 && static_cast<int>(candidate % 25) != requirements.wantNature)
                return false;
            if (requirements.wantAbilityBit >= 0 && requirements.abilityBitIndex >= 16 && static_cast<int>((candidate >> requirements.abilityBitIndex) & 1) != requirements.wantAbilityBit)
                return false;
            if (requirements.wantWurmpleEvolution >= 0 && wurmpleEvolutionFromPID(candidate) != requirements.wantWurmpleEvolution)
                return false;
            if (requirements.wantCorrelationBit >= 0 && correlationBitFromPID(candidate) != requirements.wantCorrelationBit)
                return false;
            if (requirements.wantShiny >= 0)
            {
                const uint32_t trainerShinyValue = (requirements.trainerID32 >> 16) ^ (requirements.trainerID32 & 0xFFFF);
                const uint32_t pokemonShinyValue = (candidate >> 16) ^ (candidate & 0xFFFF);
                const bool isShiny = (trainerShinyValue ^ pokemonShinyValue) < requirements.shinyThreshold;
                if (isShiny != (requirements.wantShiny != 0))
                    return false;
            }
            return true;
        }
    }

    int wurmpleEvolutionFromPID(uint32_t pidValue) noexcept
    {
        return static_cast<int>(((pidValue >> 16) % 10) / 5);
    }

    int wurmpleEvolutionToHold(uint16_t speciesId, uint32_t currentPID) noexcept
    {
        constexpr uint16_t wurmpleSpeciesId = 265;
        constexpr uint16_t silcoonSpeciesId = 266;
        constexpr uint16_t dustoxSpeciesId = 269;
        if (speciesId == wurmpleSpeciesId)
            return wurmpleEvolutionFromPID(currentPID);
        if (speciesId >= silcoonSpeciesId && speciesId <= dustoxSpeciesId)
            return (speciesId - silcoonSpeciesId) >> 1; // Silcoon, Beautifly -> 0; Cascoon, Dustox -> 1
        return -1;
    }

    int correlationBitFromPID(uint32_t pidValue) noexcept
    {
        return static_cast<int>((pidValue & 1) ^ (pidValue >> 31));
    }

    uint8_t genderFromPID(uint32_t pidValue, uint8_t genderRatio) noexcept
    {
        if (genderRatio == 255)
            return 2;
        if (genderRatio == 254)
            return 1;
        if (genderRatio == 0)
            return 0;
        return (pidValue & 0xFF) < genderRatio ? 1 : 0;
    }

    bool findPID(const PIDRequirements &requirements, uint32_t &pidOut) noexcept
    {
        const uint32_t trainerShinyValue = (requirements.trainerID32 >> 16) ^ (requirements.trainerID32 & 0xFFFF);
        const uint32_t lowStart = Utils::rand32() & 0xFFFF;
        const uint32_t highStart = Utils::rand32() & 0xFFFF;
        for (uint32_t lowOffset = 0; lowOffset < 0x10000; ++lowOffset)
        {
            const uint32_t low = (lowStart + lowOffset) & 0xFFFF;
            if (!lowHalfFits(requirements, low))
                continue;
            if (requirements.wantShiny == 1)
            {
                // Shiny: the high half is the low half XORed with the trainer's value and something
                // under the threshold, so only those few high halves can work.
                const uint32_t shinyStart = Utils::rand32() % requirements.shinyThreshold;
                for (uint32_t shinyOffset = 0; shinyOffset < requirements.shinyThreshold; ++shinyOffset)
                {
                    const uint32_t shinyValue = (shinyStart + shinyOffset) % requirements.shinyThreshold;
                    const uint32_t candidate = (((low ^ trainerShinyValue ^ shinyValue) & 0xFFFF) << 16) | low;
                    if (wholeFits(requirements, candidate))
                    {
                        pidOut = candidate;
                        return true;
                    }
                }
                continue;
            }
            // Anything else: nearly every high half fits, so a walk finds one within a few dozen steps.
            for (uint32_t highOffset = 0; highOffset < 0x10000; ++highOffset)
            {
                const uint32_t candidate = (((highStart + highOffset) & 0xFFFF) << 16) | low;
                if (wholeFits(requirements, candidate))
                {
                    pidOut = candidate;
                    return true;
                }
            }
        }
        return false;
    }

    namespace
    {
        /// Shiny from Gen 6 on: the trainer's value XOR the PID's halves is below this.
        constexpr uint32_t MODERN_SHINY_THRESHOLD = 16;
        /// How many draws a reroll makes before it reports that nothing fits. Every requirement
        /// below is met by at least one draw in a hundred, so running out means none can be.
        constexpr int REROLL_ATTEMPT_LIMIT = 4096;
        constexpr uint16_t UNOWN_SPECIES = 201;

        uint32_t shinyValueOf(uint32_t trainerID32, uint32_t pidValue)
        {
            return ((trainerID32 >> 16) ^ (trainerID32 & 0xFFFF)) ^ ((pidValue >> 16) ^ (pidValue & 0xFFFF));
        }

        /// The Gens 3-5 reroll for a Pokemon that has moved on to Gen 6 or later: the PID still
        /// decides what its origin game read from it, and the encryption constant follows it.
        bool rerollTransferredPID(Pokemon &pokemon)
        {
            const uint32_t currentPID = pokemon.pid();
            const uint32_t trainerID32 = pokemon.id32();
            const int originGeneration = Enums::getVersionGeneration(pokemon.originGame());
            PIDRequirements requirements;
            requirements.trainerID32 = trainerID32;
            requirements.shinyThreshold = MODERN_SHINY_THRESHOLD; // the format's own test, whatever the origin
            requirements.wantShiny = pokemon.isShiny(trainerID32, "") ? 1 : 0;
            requirements.genderRatio = getGenderRatio(pokemon.speciesID(), pokemon.form(), pokemon.getGameGroup());
            requirements.wantGender = pokemon.gender();
            if (originGeneration != 5)
            {
                requirements.wantNature = static_cast<int>(currentPID % 25);
            }
            requirements.abilityBitIndex = originGeneration == 5 ? 16 : 0;
            requirements.wantAbilityBit = static_cast<int>((currentPID >> requirements.abilityBitIndex) & 1);
            requirements.wantWurmpleEvolution = wurmpleEvolutionToHold(pokemon.speciesID(), currentPID);
            // A Gen 5 PID that ties to the trainer's ids keeps doing so (see Pokemon5BW::rerollPID).
            const int idCorrelationBit = static_cast<int>(((trainerID32 >> 16) ^ trainerID32) & 1);
            if (originGeneration == 5 && correlationBitFromPID(currentPID) == idCorrelationBit)
            {
                requirements.wantCorrelationBit = idCorrelationBit;
            }
            // A Gen 3 Unown's letter is read from its PID, so the letter has to survive the reroll.
            const bool holdsUnownLetter = originGeneration == 3 && pokemon.speciesID() == UNOWN_SPECIES;
            for (int attemptIndex = 0; attemptIndex < REROLL_ATTEMPT_LIMIT; ++attemptIndex)
            {
                uint32_t newPID = 0;
                if (!findPID(requirements, newPID))
                {
                    break;
                }
                if (newPID == currentPID || (holdsUnownLetter && unownFormFromPID(newPID) != pokemon.form()))
                {
                    continue;
                }
                pokemon.setPID(newPID);
                pokemon.setEncryptionConstant(newPID);
                return true;
            }
            Utils::logErrorToFile("rerollTransferredPID: no other PID holds what the origin game reads from it; the Pokemon is unchanged");
            return false;
        }
    }

    bool encryptionConstantIsPID(const Pokemon &pokemon) noexcept
    {
        if (!pokemon.hasEncryptionConstant())
        {
            return false;
        }
        const int originGeneration = Enums::getVersionGeneration(pokemon.originGame());
        return originGeneration >= 3 && originGeneration <= 5;
    }

    bool rerollPIDHoldingTraits(Pokemon &pokemon) noexcept
    {
        if (!pokemon.hasPID())
        {
            return false;
        }
        const uint32_t currentPID = pokemon.pid();
        if (!pokemon.hasEncryptionConstant())
        {
            // Gens 3-5: each format's own reroll already holds everything its PID decides. A
            // draw that lands on the same PID is tried again rather than reported as a change.
            for (int attemptIndex = 0; attemptIndex < 4 && pokemon.pid() == currentPID; ++attemptIndex)
            {
                pokemon.regeneratePID(pokemon.id32());
            }
            return pokemon.pid() != currentPID;
        }
        if (encryptionConstantIsPID(pokemon))
        {
            return rerollTransferredPID(pokemon);
        }

        // Gen 6 on: shininess is all the PID decides. A shiny keeps its exact shiny value -- the
        // high half is drawn and the low half solved for it -- and anything else draws until the
        // value is out of the shiny window, which almost every draw is.
        const uint32_t trainerID32 = pokemon.id32();
        const bool wasShiny = pokemon.isShiny(trainerID32, "");
        const uint32_t currentShinyValue = shinyValueOf(trainerID32, currentPID);
        const uint32_t trainerShinyValue = (trainerID32 >> 16) ^ (trainerID32 & 0xFFFF);
        for (int attemptIndex = 0; attemptIndex < REROLL_ATTEMPT_LIMIT; ++attemptIndex)
        {
            uint32_t newPID = Utils::rand32();
            if (wasShiny)
            {
                const uint32_t highHalf = newPID >> 16;
                newPID = (highHalf << 16) | ((highHalf ^ trainerShinyValue ^ currentShinyValue) & 0xFFFF);
            }
            else if (shinyValueOf(trainerID32, newPID) < MODERN_SHINY_THRESHOLD)
            {
                continue;
            }
            if (newPID == currentPID || newPID == pokemon.encryptionConstant())
            {
                continue;
            }
            pokemon.setPID(newPID);
            // The format's own shiny test has the last word. Every Gen 6+ format uses the same one,
            // so this only fires for a format that does not -- and then the old PID goes back.
            if (pokemon.isShiny(trainerID32, "") != wasShiny)
            {
                pokemon.setPID(currentPID);
                break;
            }
            return true;
        }
        Utils::logErrorToFile("rerollPIDHoldingTraits: no other PID keeps the Pokemon's shininess; the Pokemon is unchanged");
        return false;
    }

    bool rerollEncryptionConstant(Pokemon &pokemon) noexcept
    {
        if (!pokemon.hasEncryptionConstant())
        {
            return false;
        }
        if (encryptionConstantIsPID(pokemon))
        {
            return rerollPIDHoldingTraits(pokemon);
        }

        constexpr uint16_t dunsparceSpecies = 206;
        constexpr uint16_t tandemausSpecies = 924;
        const uint16_t speciesId = pokemon.speciesID();
        const uint32_t currentEncryptionConstant = pokemon.encryptionConstant();
        // From Gen 6 on, Wurmple's evolution is read from the encryption constant, not the PID.
        const int wantWurmpleEvolution = wurmpleEvolutionToHold(speciesId, currentEncryptionConstant);
        // Tandemaus and Dunsparce do not show the roll yet, but it decides what they evolve into:
        // a Family of Three Maushold, a Three-Segment Dudunsparce. Their evolved forms are matched
        // to the form they already have by correctEncryptionConstantForForm.
        const bool holdsFamilyRoll = speciesId == tandemausSpecies || speciesId == dunsparceSpecies;
        const bool rareFamilyRoll = currentEncryptionConstant % 100u == 0u;
        for (int attemptIndex = 0; attemptIndex < REROLL_ATTEMPT_LIMIT; ++attemptIndex)
        {
            uint32_t newEncryptionConstant = Utils::rand32();
            if (wantWurmpleEvolution >= 0 && wurmpleEvolutionFromPID(newEncryptionConstant) != wantWurmpleEvolution)
            {
                continue;
            }
            if (holdsFamilyRoll && rareFamilyRoll)
            {
                newEncryptionConstant -= newEncryptionConstant % 100u;
            }
            else if (holdsFamilyRoll && newEncryptionConstant % 100u == 0u)
            {
                continue;
            }
            newEncryptionConstant = correctEncryptionConstantForForm(speciesId, pokemon.form(), newEncryptionConstant);
            if (newEncryptionConstant == 0 || newEncryptionConstant == currentEncryptionConstant || newEncryptionConstant == pokemon.pid())
            {
                continue;
            }
            // Moving the low digits for the family roll can move the Wurmple value with them.
            if (wantWurmpleEvolution >= 0 && wurmpleEvolutionFromPID(newEncryptionConstant) != wantWurmpleEvolution)
            {
                continue;
            }
            pokemon.setEncryptionConstant(newEncryptionConstant);
            return true;
        }
        Utils::logErrorToFile("rerollEncryptionConstant: species " + std::to_string(speciesId) + " has no other encryption constant that keeps its evolution; the Pokemon is unchanged");
        return false;
    }
}
