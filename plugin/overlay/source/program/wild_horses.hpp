#pragma once

#include <cstdint>

#include "game.hpp"

/*
 * Wilde paarden gelijk (g_WildHorses, regels in wild_horse_rules.hpp).
 *
 * - Een wild paard krijgt een nummer en loopt daarna langs dezelfde weg als de dieren (enemy_life.cpp : EMTX, EDST, EAS).
 * - Rijdt onze speler erop, dan is het van hem : het volgt niemand meer en wordt nooit weggehaald. Zolang het geladen is, ook als hij
 *   later een ander paard neemt, meldt EAS <nummer> CoopTaken 0 dat elke 2 s. De ander haalt zijn eigen wilde exemplaar weg ; hij ziet het model van horse.cpp.
 * - Alleen een paard zonder zadel en teugels, bij een punt voor wilde paarden, waar deze speler nooit op zat, doet mee. Paarden
 *   uit de stal blijven per speler. Er gaat niets naar de save.
 * Niet getest in het spel.
 */
namespace coop::wild_horses {

    /* Spelthread, elk beeld, voor enemy_life::OnFrame. */
    void OnFrame();

    /* Vult het nummer van een wild paard in. false : geen, of het stond er al. Spelthread. */
    bool Number(coop::game::ActorInfo& info);

    /* Loopt deze acteur, met dit nummer, als wild paard mee ? Spelthread. */
    bool IsShared(const coop::game::ActorInfo& info);

    /* true : dit was "van de partner" (EAS CoopTaken) en geen animatie. Spelthread. */
    bool NoteTaken(std::uint32_t number, const char* name);

}
