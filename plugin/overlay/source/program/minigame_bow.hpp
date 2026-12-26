#pragma once

#include <cstdint>

/*
 * Boogschieten : iedereen dezelfde, snelste boog (minigame_bow_rules.hpp), alleen tijdens de minigame. Speldraad.
 *
 * Alles gebeurt in de geleende tas : minigame_guard heeft de gewone save dan al vastgelegd en houdt het opslaan tegen ; na afloop laadt hij
 * die save terug, met al zijn eigen bogen erin, en vergelijkt.
 */
namespace coop::minigame_bow {

    /* Een nieuwe partij of ronde. */
    void Begin();
    /* Bij het klaarstaan : geven, pakken, en wachten tot Link hem echt in handen heeft. waited : zo lang staat hij klaar. */
    bool Geared(bool guarded, std::uint64_t waited, std::uint64_t now);
    /* Tijdens de ronde, elk beeld : pakt hij een andere boog of andere pijlen, dan gaat dat meteen terug. Geeft of verwijdert niets. */
    void Keep(bool guarded, std::uint64_t now);
    /* Een pijl vertrekt, en : telt de pijl die toen vertrok ? */
    void Leave(std::uint64_t at);
    bool Counts(std::uint64_t shotMs);

}
