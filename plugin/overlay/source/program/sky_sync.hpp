#pragma once

#include <atomic>

#include "flags.hpp"
#include "sky_rules.hpp"

/*
 * Zelfde tijd, zelfde weer (wens van de gebruiker, 24-12-2026).
 *
 * - De relay houdt een weertabel voor de sessie bij (SKY in tools/relay.py) en die staat bij iedereen in het spel. Zelfde
 *   klimaat is dan zelfde weer, hoe ver ook ; woestijn, sneeuw en vulkaan houden het weer dat het spel daar op dat uur geeft.
 *   Ook de weersverwachting in beeld klopt. Het spel laat elke wissel zelf langzaam verlopen.
 * - Wie dicht bij een andere speler buiten loopt, volgt diens weer (SKYN), ook over de grens van een klimaat.
 * - Vraagt het spel zelf om weer (vaste plek van een quest, tussenfilm, Wizzrobe), dan gaat dat altijd voor.
 */
namespace coop::sky_sync {

    using coop::sky_rules::Table;

    inline std::atomic<bool> g_Cap { false };  /* CAP SKY 1 : deze relay houdt het weer bij */
    inline std::atomic<int>  g_Near { -1 };    /* weer van de speler dichtbij die wij volgen, -1 : niemand */
    inline coop::flags::Queue<Table, 8> g_Orders;  /* netthread -> spelthread */
    inline coop::flags::Queue<Table, 4> g_Reports; /* spelthread -> netthread */

    void Install();
    /* Spelthread, elk beeld. */
    void OnFrame();

}
