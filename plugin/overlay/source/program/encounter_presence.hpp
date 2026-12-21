#pragma once

/* Présence d'un joueur dans une rencontre commune (encounters.cpp), sans dépendance au jeu :
   testée sur l'hôte par tools/test_encounter_presence.cpp. */
namespace coop::encounters {
    /* Entrée : le joueur doit être à moins de 60 m du boss pour rejoindre une rencontre. */
    constexpr float EnterRadius = 60.0f;
    /* Maintien : un participant reste dans la rencontre tant que le boss est à moins de 160 m.
       Ganon s'éloigne à 55-81 m des joueurs dans le Sanctuaire (essai ganon08) : avec le seul rayon
       d'entrée, le départ du joueur fermait la tentative et la rouvrait au retour du boss. */
    constexpr float StayRadius = 160.0f;

    /* distance2 : carré de la distance joueur-boss ; member : présence annoncée encore valable. */
    constexpr bool InRange(float distance2, bool member) {
        const float radius = member ? StayRadius : EnterRadius;
        return distance2 < radius * radius;
    }
}
