#pragma once

#include "cutscene.hpp"
#include "dialogue_rules.hpp"
#include "seqvalue.hpp"
#include "session.hpp"

/*
 * Conversations de PNJ et lecture des répliques en mode spectateur.
 *
 * Le crochet des demandes d'événement (cutscene.cpp, main+0x110d1b8) transmet ici chaque événement
 * accepté par le jeu local. Une conversation engagée (dialogue_rules.hpp) est annoncée au partenaire
 * par la ligne TALK <flowchart> <point d'entrée> ; le relais la retransmet en TALK <joueur> ... et un
 * module plus ancien l'ignore (protocole 7 inchangé). Chez le partenaire, un bandeau indique à quel
 * PNJ l'autre parle et à quelle distance. TLINE transporte les identifiants de la boîte principale.
 * Le partenaire résout chaque réplique dans ses propres ressources. Aucun événement de quête ne démarre.
 * Réglage dialogue=0 : rien n'est annoncé ni affiché.
 */
namespace coop::dialogue {

    /* Fil du jeu, depuis le crochet des événements. */
    void OnLocalEvent(const char* flow, const char* entry, bool accepted, bool replay);
    bool OnLocalLine(const char* file, const char* label, int initialReveal);

    /* Fil du jeu, à chaque image : bandeaux des conversations du partenaire. */
    void OnFrame();

    /* Fil du jeu -> fil réseau ; fil réseau -> fil du jeu. m_Event = flowchart, m_Entry = point d'entrée. */
    inline coop::cutscene::DemoQueue g_Outgoing;
    inline coop::cutscene::DemoQueue g_Incoming;

    struct Line {
        std::uint64_t m_Stage = 0;
        std::uint64_t m_SeenAt = 0;
        coop::session::SpatialScope m_Scope {};
        unsigned m_Conversation = 0;
        unsigned m_Page = 0;
        int m_From = 0;
        char m_Bank[48] = {};
        char m_Label[48] = {};
        int m_Reveal = RevealUnknown;

        bool SamePage(const Line& other) const {
            return m_Scope.Matches(other.m_Scope) && m_From == other.m_From &&
                m_Conversation == other.m_Conversation && m_Page == other.m_Page;
        }
    };
    inline coop::SeqValue<Line> g_LocalLine;
    inline constexpr std::uint64_t LineLifetimeMs = 4500; /* zolang na de laatste melding geldt een regel nog */
    inline coop::SeqValue<Line> g_RemoteLine;

    struct Spectator {
        std::uint64_t m_At = 0;
        unsigned m_Conversation = 0;
        unsigned m_Page = 0;
        unsigned m_Mode = 0;
        int m_From = 0;
        char m_Text[513] = {};
        int m_Reveal = RevealUnknown;
        std::uint64_t m_PeerTrack = 0;
    };
    inline coop::SeqValue<Spectator> g_Spectator;
}
