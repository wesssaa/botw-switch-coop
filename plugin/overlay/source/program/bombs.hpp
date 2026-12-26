#pragma once

#include <atomic>
#include <cstdint>

#include "session.hpp"

#include "blast_rules.hpp"
#include "players.hpp"
#include "seqvalue.hpp"

/*
 * Bombes de la tablette Sheikah montrees chez le partenaire (NOTES 5.99).
 *
 * Acteurs des bombes : RemoteBomb, RemoteBomb2 (ronde, ronde amelioree), RemoteBombCube, RemoteBombCube2
 * (paquets Actor/Pack/<nom>.sbactorpack dans Pack/TitleBG.pack, RomFS 1.9.0 ; essai bm1 : « RemoteBomb »
 * apparait dans la liste des acteurs, 1,8 m au-dessus de Link, des que J1 sort la bombe, et J2 n'en voyait aucune).
 *
 * - joueur local, toutes les 3 images : ses bombes (une ronde, une cube au plus) ; le fil reseau envoie
 *   BOMB <emplacement 0 ronde / 1 cube> <type 0..4> <numero> <matrice 3x4 monde> <explosee 0/1> <scene> ;
 * - partenaire : le meme acteur cree au meme endroit (poignee de creation), pose a chaque image ; retire quand
 *   le type passe a 0 (bombe explosee ou rangee), quand le numero change ou sans nouvelles depuis ~3 s.
 * - explosion : le drapeau « explosee » et la derniere position de la bombe declenchent la mise a feu de la
 *   copie deja montree, si les deux joueurs sont toujours dans la meme scene.
 *
 * Ieder zijn eigen bom : de tablet vindt zijn bommen via eigen koppelingen (RuneMgr, main+0xb3b5f4 en +0xb3b66c), nooit
 * door acteurs te zoeken, dus de rune raakt de kopie niet en de kopie blokkeert geen eigen bom. Daarbovenop :
 * - de kopie kan niet worden opgepakt (haar enige interactie, Grab, gaat eraf) ;
 * - de kopie ontploft alleen op bericht van de eigenaar, niet door een treffer in deze wereld ;
 * - onze eigen bom gaat niet af door de ontploffing van de kopie ernaast (geen kettingreactie tussen spelers).
 */
namespace coop::bombs {

    constexpr int Slots = 2; /* 0 : bombe ronde, 1 : bombe cube */
    constexpr int CopySlots = Slots * coop::players::Max; /* kopieen : rij van de speler (player_rows.hpp) * Slots + vak */

    struct State {
        coop::session::SpatialScope m_Scope;
        std::uint32_t m_Kind = 0;   /* 0 aucune, 1..4 : type (bombs.cpp, Names) */
        std::uint32_t m_Serial = 0; /* numero de la bombe chez l'emetteur, change a chaque nouvelle bombe */
        /* 1 : la bombe m_Serial explose (explosion commencee, acteur+0x518 bit 0x20, ou disparue monde charge) ;
           m_Mtx = sa place. */
        std::uint32_t m_Exploded = 0;
        float m_Mtx[12] = {};
    };

    /* Ecrit par le fil du jeu, lu par le fil reseau. */
    inline SeqValue<State> g_Local[Slots];
    /* Ecrit par le fil reseau (messages BOMB du partenaire), lu par le fil du jeu. */
    inline SeqValue<State> g_Remote[CopySlots];

    constexpr int KindCount = 5;
    /* Nom de l'acteur pour un type (nullptr pour 0 ou un type inconnu). */
    const char* KindName(std::uint32_t kind);

    /* Fil du jeu, chaque image. */
    void OnFrame();

#ifdef COOP_TEST_KIT
    /* Tweede manier voor de bompijl van de partner (arrows.cpp, spelthread ; testmaat "pijl variant 2") : elk beeld hoeveel
       onzichtbare bommen klaar moeten liggen (0 : ruim op) en waar ze wachten ; StartBlast laat er een ontploffen op at, met
       beeld en geluid van acteur look. Onwaar : er ligt er nog geen klaar. */
    void PrepareBlasts(int count, const float (&park)[3]);
    bool StartBlast(const float (&at)[3], std::uintptr_t look);
#endif

    /* Bommen die nu in onze wereld ontploffen, van ons en van de partner. Geschreven op de speldraad, elke draad leest. */
    inline SeqValue<coop::blast_rules::List> g_Blasts;
    /* Kwam deze klap van een bom van de partner ? Zijn nummer, anders 0 (blast_rules.hpp). Elke draad. */
    inline std::uint32_t FromPartnerBlast(const float* at, const float* push) {
        coop::blast_rules::List list;
        for (int i = 0; i < 4; i++)
            if (g_Blasts.TryLoad(list))
                return coop::blast_rules::FromPartner(list, at, push);
        return 0;
    }

    /* Essai (COOP_TEST_BOMB_SELF) : nombre d'appuis du bouton d'essai, lu par le fil du jeu. */
    inline std::atomic<int> g_TestStep { 0 };

}
