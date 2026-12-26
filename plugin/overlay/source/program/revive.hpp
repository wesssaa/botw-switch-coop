#pragma once

/*
 * Sauvetage par le partenaire. A la mort de Link, le jeu appelle tryRevive(joueur) (fee, Grace de
 * Mipha) ; s'il renvoie faux, c'est le Game Over. Le crochet laisse d'abord le jeu essayer ; si rien
 * ne sauve Link et que le partenaire est la (reglages revive*, config.hpp), Link repart avec
 * 3 cœurs. NOTES 5.37.
 *
 * Redden werkt over de hele wereld : de partner hoeft alleen verbonden en levend te zijn. De wachttijd (120 s) hoort bij
 * de REDDER : elke speler heeft een eigen klok. De relay houdt ze bij (RCLK <redder> <seconden>), dus herladen of
 * opnieuw verbinden zet niets terug. Met drie of vier spelers redt de dichtstbijzijnde die leeft en wiens klok op nul staat.
 */
#include <atomic>
#include <cstdint>

namespace coop::revive {

    /* Pose le crochet (BOTW 1.9.0 seulement). */
    void Install();

    /* clock::NowMs waarop wij weer iemand kunnen redden ; 0 = nu. */
    inline std::atomic<std::uint64_t> g_OwnReadyMs { 0 };

    /* Resterende seconden (0 = kan redden). Elke draad. PartnerLeft met meer spelers : tot de eerste ons weer kan redden. */
    int OwnLeft();
    int PartnerLeft();

    /* Netwerkdraad : RCLK, SAVED van de partner (wij redden), partner of verbinding weg. */
    void OnClock(int id, int seconds);
    void OnSaved();
    void OnPartnerGone(int id);  /* 0 : iedereen */

    /* Sauvetage a annoncer au partenaire (message SAVED, net_probe.cpp) : distance en metres, -1 = rien. */
    inline std::atomic<int> g_PendingSaved { -1 };
    inline std::atomic<int> g_SavedBy { 0 };  /* wie ons redde, gezet voor g_PendingSaved */

    /* Instant (clock::NowMs) du dernier passage dans tryRevive (fee, Mipha ou partenaire) : la vie
       remonte alors sans repas (status.cpp). */
    inline std::atomic<std::uint64_t> g_LastReviveCallMs { 0 };

}
