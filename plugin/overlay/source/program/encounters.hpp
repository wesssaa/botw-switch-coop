#pragma once

#include <cstddef>
#include <cstdint>

#include "game.hpp"

/*
 * Rencontres communes (docs/FIN_DU_JEU.md, tools/relay.py) : les ennemis de quête protégés et les Fléaux des
 * Créatures restent individuels, sauf pendant une rencontre ouverte par le relais quand les deux joueurs sont
 * presents dans la meme carte. Alors seulement, les degats de chacun s'appliquent chez l'autre, par tentative.
 * L'IA, les cinématiques de combat et le dernier coup restent locaux. La progression suit ses propres règles.
 */
namespace coop::encounters {

    /* Fil du jeu, avant le passage des vies d'ennemis (enemy_life.cpp). */
    void BeginPass(std::uint64_t stageRevision);

    /* Fil du jeu : un ennemi de quete protege rencontre pendant ce passage. */
    void OnQuestEnemy(const coop::game::ActorInfo& info);

    /*
     * Fil du jeu : een grote baas waarvan ieder zijn eigen exemplaar heeft (solo_rules.hpp). Vechten er meer spelers tegen, dan
     * telt de schade van iedereen. actorId : dit exemplaar ; sinceHitUs : sinds onze laatste klap. Geeft zijn leven terug ;
     * killed : hij is hier door de klap van een ander gestorven.
     */
    int OnSoloEnemy(const coop::game::ActorInfo& info, std::uint32_t actorId, int life, int maxLife, std::uintptr_t lifePtr,
        std::uint64_t sinceHitUs, bool& killed);

    /* Fil reseau : ENCON / ENCOFF / ENCD du relais. Vrai si la ligne est prise. */
    bool OnLine(const char* line);

    /* Fil reseau : invalide les messages du relais précédent. */
    void EnableIndexedBeast();
    void OnDisconnect();

    /* Fil reseau : prochaine ligne a envoyer (ENC, ENCD), terminee par \n. */
    bool PopOutgoing(const coop::game::LoadedStage& stage, char* out, std::size_t cap);

}
