#pragma once

#include <cstdint>

/*
 * Minigame boogschieten : acht golven van acht doelen, twee minuten, meeste punten wint. De regels staan in minigame_archery_rules.hpp,
 * minigame.cpp doet de rest (vragen, reizen, aftellen, klok, uitslag). Speldraad, tenzij er iets anders staat.
 *
 * De doelen zijn eigen kopieen van schietdoelen van het spel zonder AI, botsing of leven (tools/build_puppet.py). arrows.cpp volgt onze
 * pijlen toch al ; hij meldt elk stukje van hun baan, en een doel is raak als dat stukje er doorheen gaat. Geen haak nodig.
 */
namespace coop::minigame_archery {

    /* Nieuwe ronde : alles weer vrij, nul punten. De klok loopt pas na Start. */
    void Begin(std::uint32_t run, int round);
    void Start(std::uint64_t now);
    int Points();

    /* Elk beeld vanaf het klaarstaan tot en met de uitslag. alone : niemand anders speelt mee, dus geen server nodig. */
    void OnFrame(const float (&player)[3], bool alone, std::uint64_t now);

    /* Het spel kent de doelen niet (mod-bestanden van een oudere versie). */
    bool Broken();

    void Remove();
    void Forget();                  /* laden : het spel heeft zijn acteurs zelf al opgeruimd */

    /* arrows.cpp : wil dit spel onze pijlen zien, ook als er niemand anders is ? */
    bool Watching();
    /* Een stukje van de baan van onze pijl ; shotMs : wanneer hij vertrok. Waar : raak, de pijl mag weg. */
    bool OnArrow(std::uint32_t kind, std::uint64_t shotMs, const float (&from)[3], const float (&to)[3], std::uint64_t now);

    /* Netwerkdraad : MGHIT (minigame_archery_rules.hpp). */
    bool OnLine(const char* line);
    int TakeLines(char* out, int cap);

#ifdef COOP_REMOTE_PAD
    /* Proef (minigame::DebugCommand 40 + code) : 0..7 het doel in dat vak is geraakt, 10..17 Link kijkt naar dat doel. */
    void DebugCommand(int code);
#endif

}
