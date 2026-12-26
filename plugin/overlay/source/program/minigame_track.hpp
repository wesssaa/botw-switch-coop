#pragma once

#include "minigame_rules.hpp"

#include <cstddef>

/*
 * De baan duidelijk maken, alleen op dit scherm : vlaggen langs beide kanten (hoogstens 12 tegelijk, rond Link), een kaartspeld van het
 * spel bij de volgende poort, en bovenin beeld welke poort het is, hoe ver en welke kant op. Alles komt uit de baanbeschrijving
 * (minigame_courses.hpp). Speldraad, tenzij er iets anders staat. Nog niet in het spel gezien.
 */
namespace coop::minigame_track {

    /* Elk beeld tijdens klaarstaan, aftellen en spelen. quiet : de poorten vragen dit beeld al iets aan. */
    void OnFrame(const minigame_rules::Course& course, int next, const float (&player)[3], bool racing, bool quiet);
    void Remove();
    void Forget();                             /* laden : het spel heeft zijn acteurs zelf al opgeruimd */

    /* Elke draad : de regel bovenin. false : niets te tonen. */
    bool Guide(char* out, std::size_t cap);

}
