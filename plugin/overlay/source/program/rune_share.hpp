#pragma once

#include "spatial_scope.hpp"

#include <atomic>
#include <cstdint>

/*
 * Magnesis en Stasis samen (instelling rune_share, standaard aan).
 *
 * Wie een voorwerp met Magnesis vastpakt of met Stasis stilzet, is daar meteen de leider van, tot het weer stilligt. Hij
 * stuurt de stand ervan elk beeld (RUNE) ; de ander zet de gewone volgregels (enemy_life.cpp) voor dat voorwerp uit en
 * laat zijn kopie vloeiend meebewegen (rune_stream.hpp). De relay laat maar een speler tegelijk toe : wie als eerste
 * binnenkomt wint, de ander krijgt diens berichten en laat dan zelf los.
 *
 *   RUNE <soort> <HashId> <ms> <matrix 3x4> <scene>   soort 1 vastgehouden, 2 stilgezet, 3 losgelaten en nog in beweging, 0 klaar
 *   RIMP <HashId> <stoot x y z> <raakpunt x y z> <4 getallen van het spel> <scene>   klap op een stilgezet voorwerp
 *   RSUM <HashId> <stoot x y z> <raakpunt x y z> <klappen> <scene>   alles bij elkaar, van de leider ; dat is de richtingspijl.
 *        Bij elke verandering en elke seconde (CAP RSUM 1). Zonder RSUM telt ieder de klappen (RIMP) zelf op.
 *
 * De runes van de ander blijven vrij : zijn Magnesis- en Stasis-beheer in het spel wordt niet gebruikt, alleen het
 * voorwerp zelf (vlag "stilgezet", kleur, kettingen) wordt aangepast.
 */
namespace coop::rune_share {

    enum Kind : std::uint32_t { Done = 0, Held = 1, Frozen = 2, Loose = 3 };

    struct Move {
        coop::session::SpatialScope m_Scope;
        std::uint32_t m_Kind = Done;
        std::uint32_t m_Hash = 0;
        std::uint32_t m_TimeMs = 0;
        float m_Mtx[12] = {};
        int m_From = 0;                    /* bij ontvangst : wie het vasthoudt */
    };

    struct Impulse {
        coop::session::SpatialScope m_Scope;
        std::uint32_t m_Hash = 0;
        float m_Impulse[3] = {};
        float m_Point[3] = {};
        std::int32_t m_Args[4] = {};
    };

    /* Verzamelde stoot van een stilgezet voorwerp : de richtingspijl. */
    struct Sum {
        coop::session::SpatialScope m_Scope;
        std::uint32_t m_Hash = 0, m_Hits = 0;
        float m_Impulse[3] = {};
        float m_Point[3] = {};
    };

    /* Een lezer ; meerdere schrijvers mogen (klappen komen uit de actordraden van het spel). */
    template <typename T, std::uint32_t Size>
    class Queue {
    public:
        bool Push(const T& v) {
            while (m_Lock.test_and_set(std::memory_order_acquire)) {
            }
            const auto head = m_Head.load(std::memory_order_relaxed);
            const bool room = head - m_Tail.load(std::memory_order_acquire) < Size;
            if (room) {
                m_Items[head % Size] = v;
                m_Head.store(head + 1, std::memory_order_release);
            }
            m_Lock.clear(std::memory_order_release);
            return room;
        }
        bool Pop(T& out) {
            const auto tail = m_Tail.load(std::memory_order_relaxed);
            if (tail == m_Head.load(std::memory_order_acquire))
                return false;
            out = m_Items[tail % Size];
            m_Tail.store(tail + 1, std::memory_order_release);
            return true;
        }

    private:
        T m_Items[Size] {};
        std::atomic<std::uint32_t> m_Head { 0 }, m_Tail { 0 };
        std::atomic_flag m_Lock = ATOMIC_FLAG_INIT;
    };

    inline Queue<Move, 64> g_Outgoing, g_Incoming;
    inline Queue<Impulse, 32> g_ImpulseOut, g_ImpulseIn;
    inline Queue<Sum, 8> g_SumOut, g_SumIn;
    inline std::atomic<bool> g_SumCap { false }; /* de server kent RSUM */

    void Install();

    /* Speldraad, elk beeld, voor remote_actor en enemy_life. */
    void OnFrame();
    /* Speldraad, elk beeld dat de pop getekend wordt : straal van zijn Slate naar het voorwerp. */
    void OnFramePuppet(const float puppetMtx[12]);
    /* Hetzelfde voor elke pop : pop 0 is de maat, from zijn verbindingsnummer, slate de stand van zijn Slate (nullptr : onbekend). */
    void ShowBeam(int pop, int from, const float puppetMtx[12], const float* slate);
    /* Wij houden nu iets vast met Magnesis. Speldraad. */
    bool HoldsMetal();
    /* Hoe steil de partner zijn Magnesis-voorwerp omhoog houdt (sinus, omlaag negatief) ; 0 als hij niets vasthoudt. Speldraad. */
    float RemoteHeldRise(int pop = 0);

    /* De gewone volgregels blijven van dit voorwerp af (wij of de partner zijn ermee bezig). Speldraad. */
    bool Owns(std::uint32_t hashId);
    /* Onze kopie beweegt nu met die van de partner mee. Speldraad. */
    bool Follows(std::uint32_t hashId);

}
