#pragma once

#include <atomic>
#include <cstdint>

/*
 * Kleding voor allebei (demande de l'utilisateur, 2026-12-20 : « als de ander die al heeft... », bijvoorbeeld de
 * Warm Doublet van de oude man, nodig voor de koude shrine op het plateau). Een kledingstuk dat de een in deze sessie
 * krijgt (kist, quest, beloning, winkel), komt ook in de tas van de ander, als die het nog niet heeft (in geen enkele
 * versie).
 *
 * - Alleen nieuwe stukken : bij elke verbinding of laadbeurt wordt de tas eerst opgenomen (geen overdracht van wat
 *   er al was).
 * - Alleen de basisversie (niet verbeterd bij een Grote Fee) : een verbetering wordt niet gedeeld
 *   (botw-coop/combat-stats.txt, keten NextRankName).
 * - Bericht ARMR <naam> ; niets wordt toegepast tijdens een filmpje of laadbeurt (in de wachtrij).
 * Reglage : share_armor=0 dans romfs/botw-coop.txt.
 */
namespace coop::item_share {

    struct Msg {
        char m_Name[48] = {};
        std::int32_t m_From = 0;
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

    private:
        static constexpr std::uint32_t Capacity = 64;
        Msg m_Items[Capacity];
        std::atomic<std::uint32_t> m_Head { 0 };
        std::atomic<std::uint32_t> m_Tail { 0 };
    };

    inline Queue g_Outgoing; /* fil du jeu -> fil reseau */
    inline Queue g_Incoming; /* fil reseau -> fil du jeu */

    /* Fil du jeu, a chaque image. */
    void OnFrame();

}
