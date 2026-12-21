// Compiler et exécuter sur l'hôte avec un compilateur C++17.
#include "../plugin/overlay/source/program/encounter_presence.hpp"
#include "../plugin/overlay/source/program/anim_state.hpp"

#include <cassert>
#include <cstdio>

using coop::encounters::InRange;
using coop::anim_state::ReadyBeastEyes;

static_assert(ReadyBeastEyes(1, {0, 0, 0x23fff}, false) == 0);
static_assert(ReadyBeastEyes(1, {0, 0, 0x23fff}, true) == 1);
static_assert(ReadyBeastEyes(1, {0, 8, 0x23fff}, true) == 0);
static_assert(ReadyBeastEyes(1, {8, 8, 0x23fff}, true) == 0);
static_assert(ReadyBeastEyes(1, {1, 0xffffffffu, 0x23fff}, true) == 0);
static_assert(ReadyBeastEyes(1, {1, 1, 0xffffffffu}, true) == 0);
static_assert(ReadyBeastEyes(1, {1, 1, 0x23ffe}, true) == 0);
static_assert(ReadyBeastEyes(1, {0x211, 0x211, 0x23fff}, false) == 1);
static_assert(ReadyBeastEyes(0x20000, {0x20000, 0x20000, 0x23fff}, true) == 0);

static float Sq(float d) { return d * d; }

int main() {
    // Entrée : 60 m.
    assert(InRange(Sq(59.0f), false));
    assert(!InRange(Sq(61.0f), false));
    // Essai ganon08 : Ganon a 81 m d'un participant ; la tentative ne doit plus se fermer.
    assert(InRange(Sq(81.3f), true));
    assert(InRange(Sq(159.0f), true));
    // Au-delà du maintien, le joueur quitte la rencontre (boss parti ou joueur hors de l'arène).
    assert(!InRange(Sq(161.0f), true));
    // Un joueur arrivé tard n'entre qu'à 60 m, même si le boss est à 81 m.
    assert(!InRange(Sq(81.3f), false));
    std::puts("presence des rencontres : OK");
    return 0;
}
