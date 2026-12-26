#pragma once

/*
 * Paarden bij alle spelers hetzelfde (g_HorseLooks, regels in horse_seed.hpp) : aantal en soort van de wilde groepjes, en manen en
 * vacht van elk paard dat het spel nieuw maakt. Geen haak en geen bericht : drie aanroepen in main 1.9.0 zijn verlegd.
 *
 * - main+0x787d58 : aantal paarden bij een punt (WildHorseCreate, alleen als de kaart er geen getal voor geeft).
 * - main+0x788608 : soort van paard nummer w26 van dat punt.
 * - main+0x11a58f8 : het paard vraagt om HorseRandomSeed. Het spel heeft dat zelf (voor paarden van reizigers) : met zo'n getal kiest
 *   een paard zijn manen en vacht uit eigen vast toeval. Gaf niemand er een, dan geven wij er een uit zijn plek.
 *
 * Een paard uit de stal of uit de save krijgt zijn manen en vacht uit de save, die gaan voor (main+0x11be86c, 0x11c1790). Wij lezen
 * en schrijven niets in de save. Niet getest in het spel.
 */
namespace coop::horse_roll {

    void Install();

    /* Spelthread, elk beeld : houdt de dag van de sessie bij. */
    void OnFrame();

}
