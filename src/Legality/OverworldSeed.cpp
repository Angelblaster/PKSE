#include "Legality/OverworldSeed.h"

#include "Pokemon/Moveset8LA.h" // the move shop an Alpha's move is drawn from

namespace Legality
{
    namespace
    {
        constexpr uint32_t IV_UNSET = 0xFF;
        constexpr uint8_t GENDER_RATIO_MALE_ONLY = 0;     // PKHeX PersonalInfo.RatioMagicMale
        constexpr uint8_t GENDER_RATIO_FEMALE_ONLY = 254; // RatioMagicFemale
        constexpr uint8_t GENDER_RATIO_GENDERLESS = 255;  // RatioMagicGenderless

        /// PKHeX ShinyUtil.GetShinyXor over a PID and a trainer's ID32.
        uint32_t shinyXor(uint32_t pidValue, uint32_t trainerID32)
        {
            const uint32_t component = pidValue ^ trainerID32;
            return (component ^ (component >> 16)) & 0xFFFF;
        }
    }

    Overworld8LAEntity drawOverworld8LAEntity(uint64_t entitySeed, uint32_t trainerID32, const Overworld8LAParameters &parameters) noexcept
    {
        constexpr uint32_t shinyThreshold = 16;
        Overworld8LAEntity entity;
        Xoroshiro128Plus xoroshiro(entitySeed);
        entity.encryptionConstant = static_cast<uint32_t>(xoroshiro.nextBelow());
        xoroshiro.nextBelow(); // the fake trainer id the extra shiny rolls compare against
        uint32_t drawnPID = static_cast<uint32_t>(xoroshiro.nextBelow());
        // ShinyUtil.ForceShinyState: shiny by the trainer's real ids, or not shiny at all.
        const bool shiny = shinyXor(drawnPID, trainerID32) < shinyThreshold;
        if (parameters.forceShiny && !shiny)
        {
            const uint32_t lowHalf = drawnPID & 0xFFFF;
            drawnPID = (((trainerID32 & 0xFFFF) ^ (trainerID32 >> 16) ^ lowHalf) << 16) | lowHalf;
        }
        else if (!parameters.forceShiny && shiny)
        {
            drawnPID ^= 0x10000000;
        }
        entity.drawnPID = drawnPID;

        // HP, ATK, DEF, SPA, SPD, SPE -- the guaranteed 31s placed first, then the rest drawn.
        uint32_t individualValues[6] = {IV_UNSET, IV_UNSET, IV_UNSET, IV_UNSET, IV_UNSET, IV_UNSET};
        for (int flawlessIndex = 0; flawlessIndex < parameters.flawlessIVs; ++flawlessIndex)
        {
            uint32_t statIndex = 0;
            do
            {
                statIndex = static_cast<uint32_t>(xoroshiro.nextBelow(6));
            }
            while (individualValues[statIndex] != IV_UNSET);
            individualValues[statIndex] = 31;
        }
        for (uint32_t &individualValue : individualValues)
        {
            if (individualValue == IV_UNSET)
            {
                individualValue = static_cast<uint32_t>(xoroshiro.nextBelow(32));
            }
        }
        entity.drawnIV32 = individualValues[0] | (individualValues[1] << 5) | (individualValues[2] << 10) | (individualValues[5] << 15) | (individualValues[3] << 20) | (individualValues[4] << 25);

        entity.abilityIndex = static_cast<uint8_t>(xoroshiro.nextBelow(2));
        switch (parameters.genderRatio)
        {
        case GENDER_RATIO_GENDERLESS:
            entity.gender = 2;
            break;
        case GENDER_RATIO_FEMALE_ONLY:
            entity.gender = 1;
            break;
        case GENDER_RATIO_MALE_ONLY:
            entity.gender = 0;
            break;
        default:
            entity.gender = xoroshiro.nextBelow(252) + 1 < parameters.genderRatio ? 1 : 0;
            break;
        }
        entity.nature = static_cast<uint8_t>(xoroshiro.nextBelow(25));
        if (parameters.alpha)
        {
            entity.heightScalar = 255;
            entity.weightScalar = 255;
        }
        else
        {
            entity.heightScalar = static_cast<uint8_t>(xoroshiro.nextBelow(0x81) + xoroshiro.nextBelow(0x80));
            entity.weightScalar = static_cast<uint8_t>(xoroshiro.nextBelow(0x81) + xoroshiro.nextBelow(0x80));
        }
        return entity;
    }

    uint16_t alphaMoveFromSeed8LA(uint64_t alphaSeed, uint16_t species, uint8_t form) noexcept
    {
        const Pokemon::Moveset8LA moveset = Pokemon::getMoveset8LA(species, form);
        const int offeredCount = __builtin_popcountll(moveset.moveShopBits);
        if (offeredCount == 0)
        {
            return 0;
        }
        Xoroshiro128Plus alphaRandom(alphaSeed);
        int remaining = static_cast<int>(alphaRandom.nextBelow(static_cast<uint64_t>(offeredCount)));
        // PersonalInfo8LA.GetMoveShopIndex: the record index of the n-th move the shop offers.
        for (size_t recordIndex = 0; recordIndex < Pokemon::MOVE_SHOP_COUNT_8LA; ++recordIndex)
        {
            if (((moveset.moveShopBits >> recordIndex) & 1) == 0)
            {
                continue;
            }
            if (remaining == 0)
            {
                return Pokemon::MOVE_SHOP_MOVES_8LA[recordIndex];
            }
            --remaining;
        }
        return 0;
    }
}
