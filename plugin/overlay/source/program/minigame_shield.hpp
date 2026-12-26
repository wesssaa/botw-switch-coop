#pragma once

#include <cstdint>

/*
 * Schildsurfen : iedereen hetzelfde, snelste schild (minigame_shield_rules.hpp), alleen tijdens de minigame. Speldraad.
 *
 * Zoals de boog bij boogschieten : alles gebeurt in de geleende tas. minigame_guard heeft de gewone save dan al vastgelegd en houdt het
 * opslaan tegen ; na afloop laadt hij die save terug en vergelijkt hem.
 */
namespace coop::minigame_shield {

    /* Een nieuwe partij of ronde. */
    void Begin();
    /* Bij het klaarstaan : geven en omdoen. waited : zo lang staat hij klaar. Waar : wat het schild betreft kan het beginnen. */
    bool Geared(bool guarded, std::uint64_t waited, std::uint64_t now);
    /* Tijdens de race, elk beeld : het schild blijft heel. */
    void Keep(const float (&player)[3], std::uint64_t now);

}
