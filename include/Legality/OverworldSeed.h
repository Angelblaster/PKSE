#ifndef LEGALITY_OVERWORLD_SEED_H
#define LEGALITY_OVERWORLD_SEED_H

#include <cstdint>

/**
 * The Switch games' overworld RNG, as PKHeX models it, for the creator.
 *
 * Sword/Shield and Legends: Arceus draw a wild Pokemon's encryption constant, PID, IVs and size --
 * Legends: Arceus also its ability, gender and nature -- from one Xoroshiro128+ seeded for that
 * Pokemon. PKHeX rebuilds that seed from the constant (and the PID) and replays it; the creator
 * draws it forwards the same way. Sword/Shield's draw lives in EncounterCreate.cpp; Legends:
 * Arceus's is here because its known answers (PKHeX's Wild8aRNGTests) are worth checking directly.
 */
namespace Legality
{
    /// PKHeX Xoroshiro128Plus: a 64-bit seed and the fixed second state word.
    class Xoroshiro128Plus
    {
    public:
        static constexpr uint64_t XOROSHIRO_CONSTANT = 0x82A2B175229D6A5BULL; ///< PKHeX XOROSHIRO_CONST

        explicit Xoroshiro128Plus(uint64_t seed) noexcept : firstState(seed), secondState(XOROSHIRO_CONSTANT) {}

        uint64_t next() noexcept
        {
            const uint64_t nextValue = firstState + secondState;
            const uint64_t mixed = secondState ^ firstState;
            firstState = rotateLeft(firstState, 24) ^ mixed ^ (mixed << 16);
            secondState = rotateLeft(mixed, 37);
            return nextValue;
        }

        /// PKHeX NextInt: the next value masked to the bits `exclusiveMaximum - 1` needs, redrawn
        /// until it falls below the maximum. The default is NextInt()'s uint.MaxValue, which rejects
        /// exactly 0xFFFFFFFF.
        uint64_t nextBelow(uint64_t exclusiveMaximum = 0xFFFFFFFFULL) noexcept
        {
            const uint64_t largest = exclusiveMaximum - 1;
            uint64_t mask = 0;
            while (mask < largest)
            {
                mask = (mask << 1) | 1;
            }
            while (true)
            {
                const uint64_t maskedValue = next() & mask;
                if (maskedValue < exclusiveMaximum)
                {
                    return maskedValue;
                }
            }
        }

    private:
        static uint64_t rotateLeft(uint64_t bits, int shift) noexcept { return (bits << shift) | (bits >> (64 - shift)); }

        uint64_t firstState;
        uint64_t secondState;
    };

    /// How a Legends: Arceus encounter is drawn (PKHeX OverworldParam8a, with one roll).
    struct Overworld8LAParameters
    {
        uint8_t flawlessIVs = 0;
        bool alpha = false;      ///< an Alpha's height and weight are 255, with no draw for them
        bool forceShiny = false; ///< Shiny.Always; otherwise the draw is made non-shiny
        uint8_t genderRatio = 0; ///< the personal table's ratio, or 0 / 254 / 255 for a fixed gender
    };

    /// What one entity seed decides.
    struct Overworld8LAEntity
    {
        uint32_t encryptionConstant = 0;
        uint32_t drawnPID = 0;
        uint32_t drawnIV32 = 0;   ///< PKHeX IV32: HP, ATK, DEF, SPE, SPA, SPD
        uint8_t abilityIndex = 0; ///< 0 or 1: the first or second regular ability
        uint8_t gender = 0;       ///< 0 male, 1 female, 2 genderless
        uint8_t nature = 0;
        uint8_t heightScalar = 0;
        uint8_t weightScalar = 0;
    };

    /// PKHeX Overworld8aRNG.TryApplyFromSeed with one roll and no criteria: the entity drawn from
    /// `entitySeed` for the trainer whose ids are `trainerID32`. A random encounter whose PID came
    /// out shiny for that trainer is made non-shiny the game's way (PID ^ 0x10000000).
    Overworld8LAEntity drawOverworld8LAEntity(uint64_t entitySeed, uint32_t trainerID32, const Overworld8LAParameters &parameters) noexcept;

    /// PKHeX Overworld8aRNG.ApplyRandomAlphaMove: one of the moves (species, form)'s move shop
    /// offers, chosen by `alphaSeed`. 0 when the shop offers none.
    uint16_t alphaMoveFromSeed8LA(uint64_t alphaSeed, uint16_t species, uint8_t form) noexcept;
}

#endif // LEGALITY_OVERWORLD_SEED_H
