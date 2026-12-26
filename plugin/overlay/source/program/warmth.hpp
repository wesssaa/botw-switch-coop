#pragma once

#include <atomic>

/*
 * De brandende fakkel van de partner houdt ook onze Link warm (nog niet in het spel gezien).
 *
 * Een wapen dat jij zelf vasthoudt maakt in de chemie van het spel een veld warme lucht. De kopie bij de partner heeft
 * alleen een vlam voor het oog, want echt vuur zou Link kunnen branden (weapons.cpp). Daarom krijgt de temperatuur die het
 * spel voor Link opvraagt (main+0x10f2cf0 : thermometer, bibberen, kou) er hier wat bij als er zo'n vlam vlakbij is.
 * Alleen warmer, nooit te heet, en alleen voor onze eigen Link. Regel : flame_rules.hpp, WarmedBy.
 */
namespace coop::warmth {

    void Install();
    /* Spelthread, elk beeld. */
    void OnFrame();

    /* Tijdens een minigame : Link heeft het nooit te koud of te heet, dus zonder kleding is het voor iedereen gelijk. */
    inline std::atomic<bool> g_Comfort { false };

}
