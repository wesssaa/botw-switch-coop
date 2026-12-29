#pragma once

#include "world_rules.hpp"

#include <atomic>
#include <cstdint>

/*
 * Drapeaux de sauvegarde du jeu (ksys::gdt::Manager, "GameData").
 *
 * Le fil du jeu balaie les drapeaux booleens deux fois par seconde. Un drapeau
 * sauvegarde qui passe de 0 a 1 est envoye a l'autre joueur, qui le met a 1 chez
 * lui (progression monotone, decision D6). Rien n'est jamais remis a 0 par le
 * reseau. Sources et mesures : NOTES.md section 4.
 */
namespace coop::flags {

    /* A appeler une fois par image depuis le fil du jeu. */
    void OnFrame();

    /*
     * Etat d'un drapeau booleen par le hachage de son nom (fil du jeu) : -1 s'il
     * n'existe pas, -2 si la table n'est pas lisible, sinon valeur (bit 0) et
     * proprietes (bits 8 a 15 : 0x2 modifiable, 0x4 sauvegarde).
     */
    int Query(std::uint32_t hash);

    /* CRC32 van een vlagnaam : zo staan de vlaggen in het spel. */
    constexpr std::uint32_t Crc32(const char* s) {
        std::uint32_t crc = 0xffffffffu;
        for (; *s; ++s) {
            crc ^= static_cast<std::uint8_t>(*s);
            for (int k = 0; k < 8; k++)
                crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
        }
        return ~crc;
    }

    /*
     * Met un drapeau booleen local a 0 ou 1 (fil du jeu), sans l'envoyer. Pour les drapeaux d'etat non
     * sauvegardes recopies d'un autre module (inclinaison des Creatures divines, beast_rotate.cpp).
     */
    bool SetLocalState(std::uint32_t hash, bool value);

    /* Startpakket : kampioenkrachten, paraglider, 30 harten, 3 staminawielen in de save. Fil du jeu. */
    bool ApplyStarterKitFlags();

    /* Hoe ver deze spelstand is (worlds.cpp). Onwaar : nog niet in de wereld, of nog niet gelezen. Fil du jeu. */
    bool ReadProgress(world_rules::Progress& out);

    /* Hachage du drapeau booleen d'indice index dans la table du jeu ; 0 si illisible. Fil du jeu. */
    std::uint32_t HashOfBoolIndex(int index);

    /* HashId de placement des ennemis lies a une quete individuelle. */
    bool IsQuestLocalEnemy(std::uint32_t placementId, const char* scene);
    /* Baas in een van de vier Goddelijke Beesten ; niet die van het kasteel. */
    bool IsBeastBoss(std::uint32_t placementId);

    /*
     * Ecrit le minuteur de lune de sang dans le drapeau numerique WM_BloodyMoonTimer.
     * expectedLocal : valeur lue dans TimeMgr, pour reconnaitre le drapeau. Fil du jeu.
     */
    bool SetBloodMoonTimerFlag(float expectedLocal, float value);
    void LogMoonFlagState(const char* tag);
    /* 1 si le joueur a quitte le plateau (drapeau FirstTouchdown), 0 sinon, negatif si inconnu. */
    int QueryLeftPlateau();
    /* Rode dag : de nacht erna is het bloedmaan (vlag WM_BloodyDay). Fil du jeu. */
    bool IsBloodyDay();
    bool SetBloodyDay(bool on);
    /* Aantal vlaggen op 1 dat een bloedmaan wist. Leest de hele tabel : niet elk beeld. Fil du jeu. */
    int CountMoonFlags();

    /*
     * Ecrit le compteur de jours dans le drapeau entier WM_NumberOfDays (que TimeMgr relit
     * a chaque image). expectedLocal : valeur lue dans TimeMgr ; refuse si le drapeau ne
     * contient pas cette valeur. Fil du jeu.
     */
    bool SetNumberOfDaysFlag(int expectedLocal, int value);

    /*
     * Drapeau entier sauvegarde par le hachage de son nom (rupees.cpp : CurrentRupee). Fil du jeu.
     * ReadSavedS32 : false si la table ou le drapeau n'est pas lisible.
     * WriteSavedS32 : passe par TriggerParam::setS32 sur les deux tampons (comme les compteurs de terminaux),
     * seulement si le drapeau vaut encore expected ; jamais pendant une sauvegarde (saves::SaveBusy).
     */
    bool ReadSavedS32(std::uint32_t hash, std::int32_t& out);
    bool WriteSavedS32(std::uint32_t hash, std::int32_t expected, std::int32_t value);

    /* Zette relic_steps deze IsPlayed-vlag omdat een stap van de partner dat meebrengt ? Dan is het filmpje hier nog niet gezien. */
    bool WasMarkedForPartner(std::uint32_t hash);
    /* IsPlayed_<film> zetten als het filmpje hier niet kon spelen (cutscene_rules.hpp, LateFilms). Fil du jeu. */
    bool MarkFilmSeen(const char* film);

    struct Change {
        std::uint32_t m_Hash;
        std::uint32_t m_Value; /* Change_* */
        bool m_Saved = false;  /* ontvangen uit de opgeslagen stand van de server (afzender 0) */
        bool m_Live = false;   /* kwam binnen als FLAGL : net gebeurd, niet uit het blijvende geheugen */
        int m_From = 0;        /* speler die hem net zette (FLAG) ; 0 : uit het geheugen (relic_news.hpp) */
    };

    /* Valeurs de Change::m_Value. */
    constexpr std::uint32_t Change_Set       = 1; /* drapeau definitif passe a 1 */
    constexpr std::uint32_t Change_MoonReset = 2; /* drapeau « lune de sang » revenu a 0 chez nous */
    constexpr std::uint32_t Change_MoonSet   = 3; /* drapeau « lune de sang » passe a 1 */
    constexpr std::uint32_t Change_Live      = 4; /* voorwerp dat vanzelf terugkomt, hier net gepakt of kapot */
    constexpr std::uint32_t Change_MoonReal  = 5; /* hier was net de echte bloedmaan (moon_sync.cpp, zonder vlag) */
    constexpr std::uint32_t Change_MoonDone  = 6; /* stil bijgewerkt na de bloedmaan van de sessie (idem) */

    /* File a un producteur et un consommateur, sans verrou. */
    template <typename Message = Change, std::uint32_t Capacity = 4096>
    class Queue {
    public:
        bool Push(const Message& c) {
            const auto head = m_Head.load(std::memory_order_relaxed);
            const auto next = (head + 1) % Capacity;
            if (next == m_Tail.load(std::memory_order_acquire))
                return false; /* pleine */
            m_Items[head] = c;
            m_Head.store(next, std::memory_order_release);
            return true;
        }
        bool Pop(Message& out) {
            const auto tail = m_Tail.load(std::memory_order_relaxed);
            if (tail == m_Head.load(std::memory_order_acquire))
                return false;
            out = m_Items[tail];
            m_Tail.store((tail + 1) % Capacity, std::memory_order_release);
            return true;
        }

    private:
        Message m_Items[Capacity];
        std::atomic<std::uint32_t> m_Head { 0 };
        std::atomic<std::uint32_t> m_Tail { 0 };
    };

    inline Queue<> g_Outgoing; /* fil du jeu -> fil reseau */
    inline Queue<> g_Incoming; /* fil reseau -> fil du jeu */

    /*
     * Fil du jeu, appele par OnFrame (NOTES 6.17) : le compteur de terminaux restants de chaque Creature divine
     * est ramene a 5 moins le nombre de ses terminaux actives (drapeaux deja partages).
     */
    void SyncTerminalCounters();

    /*
     * Leve par le fil reseau quand un joueur distant apparait (ou apres une
     * reconnexion) : le fil du jeu renvoie alors tous ses drapeaux partages a 1.
     */
    inline std::atomic<bool> g_ResyncRequested { false };
    /* Alles wat al op 1 stond zit in g_Outgoing (WRLE, worlds.hpp). */
    inline std::atomic<bool> g_ResyncDone { false };

    /* Leve par le fil du jeu pour redemander l'etat complet au serveur (paravoile obtenue). */
    inline std::atomic<bool> g_StateRequested { false };
#ifdef COOP_TEST_KIT
    /* Proef : tussenstappen tegenhouden alsof de Beesten hier nog niet bevrijd zijn. Verandert niets aan de spelstand. */
    inline std::atomic<bool> g_TestRelicOpen { false };
#endif

}
