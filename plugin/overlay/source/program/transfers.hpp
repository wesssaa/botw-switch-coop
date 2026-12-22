#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

/*
 * Echanges d'objets transactionnels (docs/TRANSACTIONS_OBJETS.md, tools/coop_ledger.py).
 *
 * Premier type raccorde : les materiaux (type 7 de l'inventaire), un exemplaire par transfert, identifies par
 * leur nom d'acteur. Cycle :
 *  - donneur : un exemplaire quitte l'inventaire avec le marqueur D, intention TXO au relais ; le depot n'est
 *    ouvert qu'apres sa prochaine sauvegarde engagee (rapport TXL du point) ;
 *  - receveur : choisit de réclamer un dépôt (TXC) ; sur l'attribution (TXA ASSIGNED), ajoute
 *    l'objet et pose le marqueur C, sauf si ce marqueur existe deja ; livre a sa sauvegarde suivante.
 * L'inventaire et les marqueurs ne changent jamais pendant une sauvegarde (saves::SaveBusy).
 */
namespace coop::transfers {

    /* Relais avec journal (CAP TXN), fil reseau -> fil du jeu. */
    inline std::atomic<bool> g_Ledger { false };

#ifdef COOP_REMOTE_PAD
    /* Essai (bit 41 de la manette pilotee) : L+R+Y nadoen (met partner : snel geven van het gekozen voorwerp). */
    inline std::atomic<int> g_TestGive { 0 };
#endif

    /* Fil de lecture HID : mémorise le raccourci et retire les boutons consommés. */
    std::uint64_t FilterPad(std::uint64_t buttons);

    /* Fil du jeu, chaque image. */
    void OnFrame();

    enum class LineResult { Ignored, Consumed, Retry };

    /* Fil réseau : en cas de file pleine, garder la ligne en attente jusqu'au prochain passage. */
    LineResult OnLine(const char* line);

    /* Fil reseau : prochaine ligne a envoyer (terminee par \n), faux s'il n'y en a pas. */
    bool PopOutgoing(char* out, std::size_t cap);

    /* Fil reseau : volgende regel van snel geven (GIVE, GIVR, GIVD), ook zonder logboek te verzenden. */
    bool PopQuickOutgoing(char* out, std::size_t cap);

    /* Fil reseau : uitslag van het verzenden van die regel ; mislukt = een besluit gaat terug naar de gever. */
    void QuickSent(const char* line, bool ok);

    /* Fil reseau, net voor de sessie begint : wat het spel nog tijdens het verbreken in de wachtrij zette, is verlopen. */
    void DropQuickOutgoing();

    /* Fil reseau : la liaison est coupee (les reclamations en cours seront relancees par le relais a PROF). */
    void OnDisconnect();

}
