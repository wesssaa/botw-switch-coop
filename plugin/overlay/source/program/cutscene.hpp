#pragma once

#include <atomic>
#include <cstdint>

#include "session.hpp"

/*
 * Cinematiques partagees (NOTES 5.58). Chaque demande d'evenement du jeu passe par une meme
 * fonction interne (main+0x110d1b8, appelee par les deux fonctions publiques evt::Manager::callEvent).
 * Quand le jeu local demande un evenement « Demo... » (cinematique), on l'annonce au partenaire
 * (message DEMO <evenement> <point d'entree>). Chez lui, si les deux joueurs sont proches, la meme
 * cinematique est demandee au jeu par callEvent ; sinon un bandeau dit que l'autre joueur en regarde une.
 * Reglage : cutscene=0 dans botw-coop.txt coupe tout (annonce et rejeu).
 */
namespace coop::cutscene {

    /* Pose le crochet (BOTW 1.9.0 seulement). */
    void Install();

    /* Fil du jeu, a chaque image : rejoue ou annonce les cinematiques recues. */
    void OnFrame();

    /* Evenement « Demo... » demande par le jeu local (pas un rejeu) depuis sinceMs (clock::NowMs) ;
       16 derniers retenus. */
    bool PlayedLocallySinceMs(const char* event, std::uint64_t sinceMs);

    /* Een vlag ging hier net van 0 naar 1 (flags.cpp) : hoort hij bij een filmpje van LateFilms, dan melden we dat. Fil du jeu. */
    void OnFlagSet(std::uint32_t hash);

    /* Wacht dit filmpje van de partner hier nog op een rustig moment ? Fil du jeu. */
    bool IsPending(const char* event);

    /* Er veranderde iets in de wereld dat een kort camera-moment kan starten : door onszelf of door de partner.
       Alleen wie het deed ziet dat filmpje (ShortCameraFor). Tout fil. */
    void NoteWorldChange(bool byPartner);

    /* Evenement en cours dans le jeu local : dialogue, cinematique, ouverture de coffre, objet recu...
       evt::Manager::hasActiveEvent (main+0x110df98 en 1.9.0, 55 appels) teste le pointeur
       d'evenement actif a mgr+0x1d2b8. False si le gestionnaire est illisible. Tout fil. */
    bool IsEventActive();

    /* Nom du dernier evenement accepte par le jeu local (journal), "" si aucun. */
    void LastEventName(char (&out)[48]);

    /* Loopt er een moment dat je samen kunt doen (kampvuur, kookpan) ? Dan blijft de partner te zien. Fil du jeu. */
    enum class Shared : std::uint8_t { None, Fire, Cook };
    Shared Together();

    /* Leeft er een vijand binnen FightRadiusM van Link ? Loopt alle acteurs langs : niet elk beeld. Fil du jeu. */
    bool EnemyNear();

    struct Demo {
        char m_Event[48] = {};
        char m_Entry[48] = {};
        int  m_From = 0;
        coop::session::SpatialScope m_Scope; /* visite commune au moment de la reception */
        std::uint64_t m_Ms = 0; /* heure d'arrivee (fil reseau) ou de depart (fil du jeu), locale : jamais transmise */
    };

    /* File a un producteur et un consommateur, sans verrou. */
    class DemoQueue {
    public:
        bool Push(const Demo& d) {
            const auto head = m_Head.load(std::memory_order_relaxed);
            const auto next = (head + 1) % Capacity;
            if (next == m_Tail.load(std::memory_order_acquire))
                return false;
            m_Items[head] = d;
            m_Head.store(next, std::memory_order_release);
            return true;
        }
        bool Pop(Demo& out) {
            const auto tail = m_Tail.load(std::memory_order_relaxed);
            if (tail == m_Head.load(std::memory_order_acquire))
                return false;
            out = m_Items[tail];
            m_Tail.store((tail + 1) % Capacity, std::memory_order_release);
            return true;
        }

    private:
        static constexpr std::uint32_t Capacity = 16;
        Demo m_Items[Capacity];
        std::atomic<std::uint32_t> m_Head { 0 };
        std::atomic<std::uint32_t> m_Tail { 0 };
    };

    /* Fil du jeu -> fil reseau (cinematiques locales a annoncer) ; fil reseau -> fil du jeu. */
    inline DemoQueue g_Outgoing;
    inline DemoQueue g_Incoming;

#ifdef COOP_REMOTE_PAD
    /* Essai : demande au jeu local la cinematique de lune de sang (Demo011_0), annoncee comme une vraie. */
    void DebugPlayDemo();
#endif

}
