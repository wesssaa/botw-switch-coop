#pragma once

#include "flags.hpp"
#include "game.hpp"

/*
 * Points de vie des ennemis de carte, partages entre les joueurs.
 *
 * Chaque joueur garde ses propres ennemis (decision D1). Quand la vie d'un ennemi
 * baisse chez un joueur, il l'annonce (message LIFE <hachage d'objet> <vie>) ; l'autre
 * abaisse la vie de sa copie dans la meme carte si elle est plus haute. La vie ne remonte jamais par le
 * reseau, et on n'ecrit jamais moins de 1 : la mort reste repliquee par le drapeau
 * de l'ennemi (objects.cpp). Mesures : NOTES.md 5.24.
 * Komt die vlag niet, of komt een verslagen vijand zonder bloedmaan terug, dan halen wij hem in de open wereld zelf weg.
 * Uitzondering : vijanden waarvan beide spelers buit krijgen (loot_rules.hpp) sterven hier echt, met leven 0.
 */
namespace coop::enemy_life {

    void Install();

    /* A appeler une fois par image depuis le fil du jeu. */
    void OnFrame();

    /* Vijand zonder kaartnummer (night_enemies.hpp) : dit nummer hoort niet meer bij zijn acteur. Fil du jeu. */
    void Forget(std::uint32_t hashId);

    /* Outil de test : enleve `amount` points de vie a l'ennemi de carte actif le plus proche. */
    void DebugHurtNearest(int amount);
    /* Testhulp : klap op de dichtstbijzijnde grote baas (solo_rules.hpp), telt als een klap van onze speler ; last : tot leven 0. */
    void DebugHurtBoss(int amount, bool last);
    /* Outil de test : ennemis actifs a moins de radius m mis a value points de vie (1, ou 0 pour essayer la mort). */
    void DebugWeakenAll(float radius, int value);

    struct LifeMsg {
        std::uint32_t m_Hash = 0;
        std::uint32_t m_Value = 0;
        std::uint64_t m_StageRevision = 0;
        int           m_From = 0;  /* afzender, 0 = opgeslagen stand van de server */
        std::uint64_t m_AtUs = 0;  /* ontvangen op */
        std::uint32_t m_Before = 0; /* leven voor een klap van de speler zelf, 0 = onbekend (life_rules.hpp) */
    };

    inline coop::flags::Queue<LifeMsg> g_Outgoing; /* fil du jeu -> fil reseau */
    inline coop::flags::Queue<LifeMsg> g_Incoming; /* fil reseau -> fil du jeu */

    /*
     * Position des ennemis (message EMTX). Pour chaque ennemi, le joueur le plus proche
     * de lui fait foi : il envoie la matrice de sa copie, l'autre y ramene la sienne.
     * m_Dist = distance entre l'emetteur et l'ennemi, pour departager.
     */
    struct PosMsg {
        std::uint32_t m_Hash = 0;
        std::uint64_t m_StageRevision = 0;
        int           m_FromId = 0;
        float         m_Dist = 0;   /* precies 0 bij een los voorwerp : de afzender draagt of verplaatst het nu */
        float         m_Mtx[12] = {};
        /* Vrai : message EDST, distance seule, envoye par celui qui suit la copie de l'autre (NOTES 5.91). */
        bool          m_DistOnly = false;
        /* Vrai : message EOWN du serveur (NOTES 6.00) : m_FromId = joueur qui fait foi pour cet ennemi,
           m_Epoch = numero du bail (augmente a chaque changement de main). Pas de matrice ni de distance. */
        bool          m_Lease = false;
        std::uint32_t m_Epoch = 0;
    };

    /* File a un producteur et un consommateur, sans verrou (meme principe que flags::Queue). */
    class PosQueue {
    public:
        bool Push(const PosMsg& c) {
            const auto head = m_Head.load(std::memory_order_relaxed);
            const auto next = (head + 1) % Capacity;
            if (next == m_Tail.load(std::memory_order_acquire))
                return false;
            m_Items[head] = c;
            m_Head.store(next, std::memory_order_release);
            return true;
        }
        bool Pop(PosMsg& out) {
            const auto tail = m_Tail.load(std::memory_order_relaxed);
            if (tail == m_Head.load(std::memory_order_acquire))
                return false;
            out = m_Items[tail];
            m_Tail.store((tail + 1) % Capacity, std::memory_order_release);
            return true;
        }

    private:
        static constexpr std::uint32_t Capacity = 256;
        PosMsg m_Items[Capacity];
        std::atomic<std::uint32_t> m_Head { 0 };
        std::atomic<std::uint32_t> m_Tail { 0 };
    };

    inline PosQueue g_PosOutgoing;
    inline PosQueue g_PosIncoming;

    /*
     * Animations des ennemis (message EAS <hachage> <sequence> <creneau>, config::g_EnemyAnim). Celui qui
     * fait foi annonce chaque sequence demarree sur les creneaux 0 et 1 de son ennemi ; l'autre la rejoue
     * sur sa copie, dans le meme creneau. Le creneau 1 sert au Lynel (essai sw4 : ViewTerror, QuickTurn,
     * DrawWeapon, banque 0) ; aucun autre creneau vu dans les journaux.
     */
    inline constexpr int SeqSlots = 2;
    struct SeqMsg {
        std::uint32_t m_Hash = 0;
        std::uint64_t m_StageRevision = 0;
        int           m_FromId = 0;
        int           m_Slot = 0;   /* 0 ou 1 */
        char          m_Name[48] = {};
        /* Waar : bericht EWNT <hash> <reeks> <slot> <baas>, alleen voor de server. Onze kopie volgt de partner, maar dit
           wilde onze eigen AI doen : zo weet de server of de vijand ook ons gezien heeft (relay.py, AGGRO_RULES). */
        bool          m_Want = false;
        bool          m_Boss = false; /* aggro_rules::IsHeavyBoss */
    };

    class SeqQueue {
    public:
        bool Push(const SeqMsg& c) {
            const auto head = m_Head.load(std::memory_order_relaxed);
            const auto next = (head + 1) % Capacity;
            if (next == m_Tail.load(std::memory_order_acquire))
                return false;
            m_Items[head] = c;
            m_Head.store(next, std::memory_order_release);
            return true;
        }
        bool Pop(SeqMsg& out) {
            const auto tail = m_Tail.load(std::memory_order_relaxed);
            if (tail == m_Head.load(std::memory_order_acquire))
                return false;
            out = m_Items[tail];
            m_Tail.store((tail + 1) % Capacity, std::memory_order_release);
            return true;
        }

    private:
        static constexpr std::uint32_t Capacity = 128;
        SeqMsg m_Items[Capacity];
        std::atomic<std::uint32_t> m_Head { 0 };
        std::atomic<std::uint32_t> m_Tail { 0 };
    };

    inline SeqQueue g_SeqOutgoing;
    inline SeqQueue g_SeqIncoming;

    /*
     * Appele par le crochet des sequences (anim_state.cpp), sur n'importe quel fil, avant que la
     * sequence demarre. Renvoie false si elle doit etre ignoree (copie suivie, mode 2).
     */
    bool OnSequenceStart(std::uintptr_t list, const char* name, int slot, int bank);

    /* Outil de test : decale de 4 m l'ennemi de carte actif le plus proche. */
    void DebugNudgeNearest();
    /* Vrai si cet objet de carte (ennemi, objet d'enigme) suit ici la copie de l'autre joueur : son mouvement vient
       du reseau, pas de notre monde (pvp.cpp ne compte pas ses chocs). Fil du jeu. */
    bool IsFollowingPartner(std::uint32_t hashId);
    /* Vecht deze vijand nu (aggro_rules::IsFightSequence), hier of bij de partner ? Fil du jeu. */
    bool IsFighting(std::uint32_t hashId);
    /* Vecht er nu een vijand in de buurt, hier of bij de partner ? Fil du jeu. */
    bool AnyFight();

    /*
     * De partner heeft deze vijand verslagen (zijn vlag kwam ageFrames beelden geleden binnen) : waar als onze kopie
     * nog even moet blijven staan om zelf te sterven en haar buit te laten vallen. Fil du jeu (objects.cpp).
     */
    bool KeepForLoot(const coop::game::ActorInfo& info, std::uint64_t ageFrames);
    /* Zelfde plek, voor een zware vijand waarvan ieder zijn eigen heeft (solo_rules.hpp) : waar zolang de onze blijft staan. */
    bool KeepOwn(const coop::game::ActorInfo& info, bool saved);
    /* Wat de partner over deze kaartvijand stuurt (enemy_presence.cpp). Fil du jeu. */
    struct PartnerView {
        std::uint64_t m_AtUs = 0;     /* laatste EMTX of EDST, 0 = nooit */
        bool          m_HasPos = false;
        float         m_Pos[3] = {};
        int           m_Leader = 0;   /* speler die nu leidt, 0 = onbekend */
    };
    PartnerView ViewPartner(std::uint32_t hashId);

    /* Onze speler liet dit voorwerp net los na Magnesis of Stasis (rune_share.cpp) : is het een los voorwerp, dan zijn wij
       leidend tot het echt stilligt en melden wij de eindplaats. Speldraad. */
    void NoteRuneMoved(std::uint32_t hashId);
    /* Verslagen sinds de laatste bloedmaan, hier of bij de partner. Fil du jeu. */
    bool IsDead(std::uint32_t hashId);
    /* Waar als onze vijanden nu niet bewegen (menu, tussenfilm, game over, spel hangt). Elke draad. */
    bool WorldStopped();
    /* Een vlag van de bloedmaan is teruggezet : verslagen vijanden mogen weer buit geven. Fil du jeu (flags.cpp). */
    void OnBloodMoon();

    /* Outil de test : journalise la position des ennemis de carte actifs. */
    void DebugLogPositions();

}
