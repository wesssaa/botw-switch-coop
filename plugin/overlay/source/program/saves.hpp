#pragma once

/*
 * Sauvegardes coop separees : tous les chemins « save:/X » du jeu sont rediriges vers
 * « save:/coop/X ». La premiere fois, les sauvegardes normales sont COPIEES dans save:/coop/
 * (lues seulement, jamais modifiees) ; ensuite tout ce que le jeu ecrit va dans la copie.
 *
 * Methode d'apres botw-coop (docs/reverse-engineering.md, « Save files ») : crochets sur les
 * fonctions nn::fs qui prennent un chemin. Noms mangles cherches dans la table des symboles du
 * SDK au demarrage. Un symbole manquant arrête le chargement du mod avant l'ouverture
 * des sauvegardes. Une erreur de copie bloque l'accès au stockage de la partie.
 *
 * Desactivation : build avec -DCOOP_NO_SEPARATE_SAVE (le fichier de reglages est lu trop tard :
 * le jeu ouvre ses sauvegardes avant).
 */
#include "quest_share_rules.hpp"
#include "world_rules.hpp"

#include <cstdint>

namespace coop::saves {

    /* Pose les crochets (au demarrage, avant le code du jeu). */
    void Install();

    /* true si les chemins save:/ sont rediriges vers save:/coop/. */
    bool Active();

    /* Tijdens een minigame (minigame_guard) : het spel mag niet opslaan, en wat het toch schrijft gaat naar save:/coop-mini.
       Lezen gaat gewoon door. Speldraad, en alleen als er niet opgeslagen wordt. */
    void SetReadOnly(bool on);
    bool ReadOnly();   /* elke draad */

    /*
     * Evenements de sauvegarde pour le journal des transferts (docs/TRANSACTIONS_OBJETS.md). Un point est
     * « engage » quand game_data.sav d'un dossier coop a ete ouvert en ecriture, ecrit sans erreur et ferme,
     * puis que nn::fs::CommitSaveData("save") a rendu 0 (appel du jeu a main+0xe906f8, analyse 1.9.0).
     * Le retour seul de SavePouchToGameData ou un accuse reseau ne prouvent rien.
     */
    struct SaveEvents {
        std::uint32_t m_Committed;   /* points engages depuis le demarrage */
        int m_CommittedSlot;         /* dossier du dernier point engage, -1 si aucun */
        std::uint32_t m_Loaded;      /* points lus depuis le demarrage */
        int m_LoadedSlot;            /* dossier du dernier game_data.sav lu, -1 si aucun */
    };
    SaveEvents ReadEvents();

    /* Identite durable du profil coop (save:/coop/profile.id, 32 chiffres hexadecimaux), annoncee au relais
       par PROF ; nullptr tant qu'elle n'est pas lue ou si elle est illisible. */
    const char* ProfileId();

    /* Marqueur de transfert garde dans l'annexe de chaque point (coop_tx.txt) : 'D' debit, 'C' credit. */
    struct Marker {
        char m_Id[33];
        char m_Kind;
        char m_Name[48];  /* objet concerne (nom d'acteur), pour renvoyer l'intention apres un chargement */
        int m_Count;                /* quantite (0 : annexe ancienne, 1 exemplaire) */
        int m_Value;                /* durabilite d'un equipement, 0 pour un materiau */
        std::uint32_t m_ModFlags;   /* bonus d'un equipement (bits WeaponModifier) */
        std::int32_t m_ModValue;
        char m_Party[9];            /* partie coop (8 premiers chiffres du journal) ; vide : annexe ancienne */
    };

    /* Point charge (lecture de game_data.sav) ou engage (commit reussi), pour la reconciliation du relais
       (TXL / TXM / TXE, ou TXU si m_Known est faux : annexe absente ou illisible). */
    struct LoadReport {
        bool m_Known;
        std::uint64_t m_Revision;
        int m_Count;
        Marker m_Markers[512];  /* MaxMarkers de saves.cpp */
    };

    /* Ajoute un marqueur au prochain point (module des transferts, a venir). Faux si la liste est pleine.
       Le module ne doit modifier ni l'inventaire ni les marqueurs tant que SaveBusy() est vrai. */
    bool AddMarker(char kind, const char* id, const char* name, int count = 1, int value = 0, std::uint32_t modFlags = 0,
                   std::int32_t modValue = 0);

    /* Partie coop du relais connecte (CAP TXN 1 <partie>) : les nouveaux marqueurs la portent, et seuls les marqueurs
       de cette partie lui sont rapportes. Un marqueur d'une autre partie (autre journal, autre groupe) n'a aucun sens
       pour elle : le rejouer remettrait en depot un objet deja livre (essai eq1). */
    void SetParty(const char* sessionId);
    bool SameParty(const Marker& marker);

    /* Retire un marqueur (don refuse par le relais avant tout depot). */
    void RemoveMarker(char kind, const char* id);

    /* Confirmation durable TXZ, sur le fil réseau. Un point déjà en cours garde sa copie figée. */
    bool ConfirmSettlement(char kind, const char* id);

    /* Le marqueur est-il dans l'etat courant du jeu (dernier point charge + ajouts depuis) ? */
    bool HasMarker(char kind, const char* id);

    /* Le dernier point charge ou engage a-t-il une annexe lisible ? (faux : echanges suspendus au relais) */
    bool ProvenanceKnown();

    /* Vrai de la demande de sauvegarde (main+0x1152054 / +0x11520d4) jusqu'au commit ou a l'echec : les
       marqueurs de l'annexe sont figes a la demande. */
    bool SaveBusy();

    /* Marqueurs de la partie courante presents dans tous les points existants du profil (proposes au solde, TXS) :
       copie au plus max nouveaux candidats depuis le dernier appel (fil reseau). */
    int TakeSettleCandidates(Marker* out, int max);

    /*
     * Kenmerk van de Koroks (of met kind 1 : de oude resten) die opnieuw begonnen zijn (korok_reset.hpp), per spelstand, vastgelegd zoals de markeringen.
     * load : gaat omhoog bij elke geladen spelstand. SetKorokMark weigert als er sinds die load weer een geladen is.
     */
    std::uint32_t KorokMark(std::uint32_t& load, int kind = 0);
    bool SetKorokMark(std::uint32_t mark, std::uint32_t load, int kind = 0);

    /*
     * Kenmerk van de co-op-wereld (worlds.hpp) per spelstand, 0 : geen ; progress : hoe ver hij was toen hij werd opgeslagen.
     * load : gaat omhoog bij elke geladen spelstand en bij een nieuw spel ; SetWorldMark weigert als die niet meer klopt.
     */
    std::uint64_t WorldMark(std::uint32_t& load, world_rules::Progress& progress);
    bool SetWorldMark(std::uint64_t world, std::uint32_t load);
    void SetWorldProgress(const world_rules::Progress& progress, std::uint32_t load);
    void NewGame();

    /*
     * Geld per spelstand (rupee_rules.hpp, Load) : in welke wereld, de eigen teller, en de stand die daarbij hoort. SetMoney geldt
     * voor de volgende opslag ; LoadedMoney is wat er in de laatst geladen spelstand stond. m_World 0 : niet bekend.
     */
    struct Money {
        std::uint64_t m_World = 0;
        std::int32_t m_Net = 0, m_Money = 0;
    };
    void SetMoney(const Money& money);
    Money LoadedMoney();

    /*
     * Questbeloningen die nog niet in de tas pasten (quest_share.cpp), ook per spelstand : de vlag van de stap staat er al,
     * dus zonder dit was de beloning weg zodra het spel sloot. Vlag << 32 | CRC32 van de naam ; hooguit MaxOwed.
     */
    constexpr int MaxOwed = quest_share_rules::MaxOwed;
    void SetOwed(const std::uint64_t* keys, int count);
    int ReadOwed(std::uint64_t (&out)[MaxOwed]);

    /* Copie le dernier rapport s'il n'a pas encore ete envoye (fil reseau). */
    bool TakeLoadReport(LoadReport& out);

    /* Demande de renvoyer le dernier rapport connu (nouvelle entree dans une session). */
    void ResendLoadReport();

}
