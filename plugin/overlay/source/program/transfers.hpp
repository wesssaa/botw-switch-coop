#pragma once

#include "game.hpp"
#include "mail.hpp"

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

    /* ---- Geven vanuit het inventarismenu (menu_give.cpp) ---- */

    /* Draad van het menu : wanneer het inventarisscherm voor het laatst liep (ms). */
    inline std::atomic<std::uint64_t> g_InventoryMs { 0 };
    /* Speldraad -> draad van het menu : er is iets uit de tas gehaald, het open scherm moet opnieuw getekend worden. */
    inline std::atomic<bool> g_InventoryChanged { false };

    struct MenuPick {
        coop::game::PouchEntry m_Item;
        int m_Count = 1;
        bool m_Now = false;   /* meteen aanbieden, samen met wat er al klaarstaat */
    };

    /* Waarom dit voorwerp niet weg kan (tekst voor de speler), of nullptr. Elke draad. */
    const char* WhyNotGive(const coop::game::PouchEntry& item);
    /* Draad van het menu : dit voorwerp aan de partner geven ; onwaar als de wachtrij vol is. */
    bool PushMenuPick(const MenuPick& pick);
    /* Padlezing : een stick is lang genoeg vastgehouden (warp.cpp, tpa.cpp). Waar als dat het antwoord op een aanbod was. */
    bool AnswerHeld(bool yes);
    /* Elke draad : vasthouden is nu ja of nee op een aanbod. */
    bool OfferAnswerable();
    /* Draad van het menu : is de rechter stick ingedrukt sinds de vorige keer ? */
    bool TakePadGive();
    /* Draad van het menu : regel onderaan in het pauzemenu (vraag, uitslag of uitleg) ; onwaar als er niets te zeggen is. */
    bool MenuText(char* out, std::size_t cap);

    enum class LineResult { Ignored, Consumed, Retry };

    /* Fil réseau : en cas de file pleine, garder la ligne en attente jusqu'au prochain passage. */
    LineResult OnLine(const char* line);

    /* Fil reseau : prochaine ligne a envoyer (terminee par \n), faux s'il n'y en a pas. */
    bool PopOutgoing(char* out, std::size_t cap);

    /* Fil reseau : volgende regel van snel geven (GIVE, GIVR, GIVD), ook zonder logboek te verzenden. */
    bool PopQuickOutgoing(char* out, std::size_t cap);
    /* Voor wie die regel is (nummer van de speler) ; 0 : voor de relay of voor iedereen. */
    int QuickReceiver(const char* line);

    /* Speldraad : GIVX (voor ons) of GIVT (van ons af) uit de bevestigde bezorging, na de id. */
    coop::mail::Result OnMail(std::uint64_t id, const char* line);

    /* Fil reseau : uitslag van het verzenden van die regel ; mislukt = een besluit gaat terug naar de gever. */
    void QuickSent(const char* line, bool ok);

    /* Fil reseau, net voor de sessie begint : wat het spel nog tijdens het verbreken in de wachtrij zette, is verlopen. */
    void DropQuickOutgoing();

    /* Fil reseau : la liaison est coupee (les reclamations en cours seront relancees par le relais a PROF). */
    void OnDisconnect();

}
