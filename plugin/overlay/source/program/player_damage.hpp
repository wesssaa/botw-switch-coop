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
    inline constexpr int MaxPartnerBombs = 28;
    inline std::atomic<std::uintptr_t> g_PartnerBombs[MaxPartnerBombs] {};

    /* Tot dit moment (coop::clock::NowMs) krijgt onze speler geen schade : tijdens een teleport. Het spel onthoudt zelf hoe hoog
       hij hing, ook als wij hem terugzetten (24-12-2026 : 25 harten eraf na een mislukte sprong in de lucht). */
    inline std::atomic<std::uint64_t> g_SafeUntilMs { 0 };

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
     * level : 0 licht, 1 middel, 2 neer, -1 : volgt uit de schade. element (pvp_swings.hpp) : vat vlam, bevriest of krijgt een schok,
     * precies zoals het spel dat bij Link doet, dus niet met kleding of een drankje ertegen en niet twee keer vlak na elkaar.
     * Element Wind (Korokblad) : alleen de reactie, geen schade.
     * false = kon niet (haak niet actief, geen speler) : dan moet de aanroeper het leven zelf schrijven.
     */
    bool ApplyReaction(int damage, int kind, const float attacker[3], int level = -1, int element = 0);

}
