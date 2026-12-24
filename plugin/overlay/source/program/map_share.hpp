#pragma once

#include <atomic>
#include <cstdint>

/*
 * Carte partagee : les tampons (reserve de 100) et les 5 punaises de couleur (rouge, bleue, jaune, verte, violette)
 * de chaque joueur apparaissent aussi chez l'autre (carte et mini-carte).
 *
 * - Tampons : ensemble commun. Un tampon pose chez l'un est pose chez l'autre (MSTP 0) ; un tampon retire chez l'un
 *   est retire chez l'autre (MSTP 1). A chaque (re)connexion ou chargement, chacun renvoie tous ses tampons : l'autre
 *   pose ceux qui lui manquent (union, jamais de retrait a ce moment-la).
 * - Punaises : une par couleur, partagee. Celle que l'un pose, deplace ou retire change chez l'autre (MPIN). A la
 *   connexion (init = 1), une punaise recue n'ecrase la sienne que si on n'en a pas de cette couleur, ou si
 *   l'emetteur a le plus petit numero de joueur.
 * - Le tampon « partenaire » de map_marker n'est jamais partage. Rien n'est applique pendant que la carte est ouverte
 *   ou pendant un chargement (file d'attente).
 * - partner_pins=0 : zijn spelden worden niet gezet en die er al staan gaan weg, zonder dat hij er iets van merkt. Onze eigen
 *   spelden blijven en gaan gewoon naar hem. Stempels blijven gedeeld.
 * Reglage : share_map=0 dans romfs/botw-coop.txt pour couper.
 */
namespace coop::map_share {

    struct Msg {
        std::uint32_t m_Kind = 0;  /* 0 punaise, 1 tampon */
        std::int32_t  m_A = 0;     /* punaise : couleur 0..4 ; tampon : 0 pose, 1 retire */
        std::int32_t  m_B = 0;     /* punaise : 1 posee / 0 retiree ; tampon : icone */
        std::int32_t  m_Init = 0;  /* punaise : 1 = etat envoye a la connexion */
        std::int32_t  m_From = 0;  /* recu : numero du joueur emetteur */
        std::uint32_t m_Gen = 0;   /* envoi : generation (g_OutGen) ; une punaise d'une generation perimee n'est pas envoyee */
        float         m_Pos[3] = {};
    };

    class Queue {
    public:
        bool Push(const Msg& c) {
            const auto head = m_Head.load(std::memory_order_relaxed);
            const auto next = (head + 1) % Capacity;
            if (next == m_Tail.load(std::memory_order_acquire))
                return false;
            m_Items[head] = c;
            m_Head.store(next, std::memory_order_release);
            return true;
        }
        bool Pop(Msg& out) {
            const auto tail = m_Tail.load(std::memory_order_relaxed);
            if (tail == m_Head.load(std::memory_order_acquire))
                return false;
            out = m_Items[tail];
            m_Tail.store((tail + 1) % Capacity, std::memory_order_release);
            return true;
        }
        bool Full() const {
            return (m_Head.load(std::memory_order_relaxed) + 1) % Capacity == m_Tail.load(std::memory_order_acquire);
        }

    private:
        static constexpr std::uint32_t Capacity = 1024;
        Msg m_Items[Capacity];
        std::atomic<std::uint32_t> m_Head { 0 };
        std::atomic<std::uint32_t> m_Tail { 0 };
    };

    inline Queue g_Outgoing; /* fil du jeu -> fil reseau */
    inline std::atomic<std::uint32_t> g_OutGen { 0 };
    inline std::atomic<std::uint32_t> g_IncomingDropped { 0 }; /* file pleine cote reseau */
    inline Queue g_Incoming; /* fil reseau -> fil du jeu */

    constexpr int PinCount = 5;

    /* Fil du jeu, chaque image. */
    void OnFrame();

    /* Fil du jeu : met drie of vier spelers van wie speld i is. Onwaar : geen speld, een eigen speld of onbekend. */
    bool PinOwner(int i, float (&pos)[3], int& number);

}
