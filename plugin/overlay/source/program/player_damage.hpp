#pragma once

#include <atomic>
#include <cstdint>

namespace coop::player_damage {

#ifdef COOP_TEST_KIT
    /* Proef (enemy_life.cpp) : schade in kwarten hart die het spel zelf net aan onze speler gaf, 0 = niets nieuws. */
    inline std::atomic<int> g_KitDamage { 0 };
#endif

    /*
     * Vijanden (en hun schoten) die nu alleen boos zijn op de partner : hun klappen tellen niet voor onze speler.
     * Elk beeld opnieuw gevuld door enemy_life.cpp ; 0 = leeg.
     */
    inline constexpr int MaxHarmless = 48;
    inline std::atomic<std::uintptr_t> g_Harmless[MaxHarmless] {};

    /* Bommen van de partner in onze wereld (bombs.cpp, elk beeld ; 0 = leeg) : raken ons niet als elkaar raken uit staat. */
    inline constexpr int MaxPartnerBombs = 20;
    inline std::atomic<std::uintptr_t> g_PartnerBombs[MaxPartnerBombs] {};

    /* Haak op de PlayerDamageManager-calc (1.9.0). Alleen aanroepen als game::IsSupported(). */
    void Install();

    /* Rekent het spel nu schade uit voor onze speler ? Niet in een menu, tijdens laden of als het spel stilstaat. */
    bool Running();

    /*
     * Laat een treffer van de partner door het spel zelf afhandelen, zoals een klap van een vijand :
     * leven eraf (inclusief extra harten), onkwetsbaarheidstijd na een klap en de echte schrik-/
     * omverval-animatie met de juiste kant (voor/achter/links/rechts).
     * damage in kwarten hart, kind = pvp-soort (1 zwaard, 2 pijl, 3 geworpen wapen, 4 steen of kist), attacker = positie van de
     * aanvaller (mag nullptr zijn : dan komt de klap van voren). Fil du jeu.
     * false = kon niet (haak niet actief, geen speler) : dan moet de aanroeper het leven zelf schrijven.
     */
    bool ApplyReaction(int damage, int kind, const float attacker[3]);

}
