/**
 * The creator's second step: build a new Pokemon FROM one of its game's encounters, rather than
 * from the creator's blank defaults.
 *
 * The rows are Layer 3's own tables (EncounterTable.h), walked for the picked species and every
 * ancestor it could have evolved from (buildEncounterChain), so a Charizard can be built as the
 * Charmander met on its route. An encounter fills what the matcher checks -- origin game, met
 * location and level, form, ball, gender, nature, shiny policy, guaranteed IVs, alpha, the fateful
 * bit -- and, where PKHeX also ties the PID and IVs to the game's RNG in a way PKSE reproduces, the
 * PID and IVs as the game makes them: Method 1 for the Gen 3 and 4 fixed encounters, Method H/J/K
 * for their wild slots (drawn from one slot of the merged row, ClassicWildSlot), the Gen 5 PID
 * rules, and Sword/Shield's Overworld8 seed -- encryption constant, PID, IVs and size -- wherever
 * PKHeX requires it (ENCOUNTER_FLAG_OVERWORLD_SEED). A Gen 4 Pokemon also gets its encounter's
 * ground tile, and a Safari Zone or Bug-Catching Contest slot its ball. A Legends: Arceus Pokemon
 * is drawn from one Overworld8a seed (constant, PID, IVs, ability, gender, nature, size) and gets
 * the moves PKHeX requires of it: the four its learnset reaches at the met level, an Alpha's move
 * from the move shop, and the move shop's mastered flags for them.
 *
 * WHAT IS NOT OFFERED, AND WHY. In-game trades (the trade's OT, ID and nickname are not in the
 * table), Mystery Gift distributions (nor is the card), raids (their PID and IVs come from a den or
 * Tera seed) and encounters handed over as eggs.
 *
 * WHAT IS OFFERED WITH A WARNING. Encounters whose PID, encryption constant and IVs PKHeX traces
 * back to an RNG seed PKSE does not reproduce yet -- the Gen 3 roamers and the Pokewalker,
 * Legends: Z-A, the Brilliant Diamond/Shining Pearl roamers. Everything else about
 * them is filled correctly; the list marks them (EncounterFidelity::RandomSeed) so the user knows
 * PKHeX may still object.
 *
 * WHAT IS LEFT OUT, besides eggs, trades, events and raids: the Galar Mines' hidden slots outside
 * fishing (ENCOUNTER_FLAG_CURRY_ONLY), which PKHeX accepts only with the Curry Mark PKSE cannot write.
 *
 * WHAT DEPENDS ON THE TRAINER. A honey tree holds Munchlax only for the trees the trainer's ids
 * pick, so the list leaves out the others' Munchlax rows for that trainer.
 */
#ifndef LEGALITY_ENCOUNTER_CREATE_H
#define LEGALITY_ENCOUNTER_CREATE_H

#include <cstdint>
#include <string>
#include <vector>

#include "Enums/GameVersion.h"
#include "Legality/EncounterTable.h"

namespace Pokemon
{
    class Pokemon;
}

namespace Legality
{
    /// How much of what PKHeX verifies about an encounter the creator reproduces.
    enum class EncounterFidelity : uint8_t
    {
        Exact,      ///< everything PKHeX checks of this encounter is filled as the game would
        RandomSeed, ///< PKHeX ties its PID / IVs to an RNG seed the creator does not reproduce yet
    };

    struct CreatableEncounter
    {
        const EncounterRow *row = nullptr;
        uint16_t metSpecies = 0;    ///< the species it is met as: the picked one or an ancestor
        uint8_t targetForm = 0;     ///< the form the PICKED species is given
        Enums::GameVersion version = Enums::GameVersion::Invalid; ///< the game it is met in
        uint16_t metLocation = 0;   ///< a real place: a region-wide row is resolved to its first one
        uint8_t levelFloor = 0;     ///< lowest level the picked species can be, having evolved from it
        EncounterFidelity fidelity = EncounterFidelity::Exact;
    };

    /// Every encounter in `group` that can build `species`, its own first and then its ancestors',
    /// each placed in `saveVersion` when the row exists there (the game whose save is open) and in
    /// the first of its games otherwise, for the trainer whose ids are `trainerID32`. Empty when
    /// the game has no table or no row fits.
    std::vector<CreatableEncounter> listCreatableEncounters(Enums::GameVersion group, uint16_t species, Enums::GameVersion saveVersion, uint32_t trainerID32);

    /// The row's first line in the list: the place, and the ancestor it is met as when that is not
    /// the picked species ("29번도로 (치코리타)").
    std::string creatableEncounterTitle(const CreatableEncounter &encounter, uint16_t pickedSpecies);
    /// The second: how, at what level, in which game, and what the encounter fixes.
    std::string creatableEncounterDetail(const CreatableEncounter &encounter);

    /**
     * Fill `pokemon` -- a freshly built creator Pokemon of the picked species, OT and all -- with
     * the encounter. Level, met data, origin, form, ball, gender, nature, shininess, IVs and the
     * PID are rewritten; the OT, moves, nickname and the met date the creator stamped are kept.
     */
    void applyCreatableEncounter(Pokemon::Pokemon &pokemon, const CreatableEncounter &encounter);
}

#endif // LEGALITY_ENCOUNTER_CREATE_H
