#pragma once

namespace coop::player_damage {

    /* Haak op de PlayerDamageManager-calc (1.9.0). Alleen aanroepen als game::IsSupported(). */
    void Install();

    /*
     * Laat een treffer van de partner door het spel zelf afhandelen, zoals een klap van een vijand :
     * leven eraf (inclusief extra harten), onkwetsbaarheidstijd na een klap en de echte schrik-/
     * omverval-animatie met de juiste kant (voor/achter/links/rechts).
     * damage in kwarten hart, kind = pvp-soort (1 zwaard, 2 pijl, 3 voorwerp), attacker = positie van de
     * aanvaller (mag nullptr zijn : dan komt de klap van voren). Fil du jeu.
     * false = kon niet (haak niet actief, geen speler) : dan moet de aanroeper het leven zelf schrijven.
     */
    bool ApplyReaction(int damage, int kind, const float attacker[3]);

}
