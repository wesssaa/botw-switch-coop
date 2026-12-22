#pragma once

/*
 * Phase 1, etape 1 : sonde reseau.
 * Demarre un thread qui ouvre une connexion TCP vers un serveur de test sur le
 * PC hote, envoie une ligne et lit la reponse. Tout est journalise.
 * Les fonctions du SDK sont resolues par leur nom a l'execution (dynsym) : si
 * l'une manque, la sonde le dit et s'arrete sans rien appeler.
 */
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace coop::net_probe {

    void Start();

    /* Naam van een speler voor de meldingen: zijn bijnaam als hij er een stuurde, anders "Speler N".
       Te gebruiken als Name(id).c binnen een snprintf (de tijdelijke waarde leeft tot het einde van de regel). */
    struct PlayerName { char c[40]; };
    PlayerName Name(int id);

    /* Hoe vaak speler `id` de sessie verliet (BYE) : zijn nummer kan daarna van een ander zijn. */
    inline std::atomic<std::uint32_t> g_Byes[16] {};

}
