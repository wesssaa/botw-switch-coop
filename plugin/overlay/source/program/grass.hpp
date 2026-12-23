#pragma once

#include <atomic>
#include <cstdint>

#include "session.hpp"

/*
 * Gras en kleine bomen die een speler maait, omhakt of in brand steekt, ook bij de ander.
 *
 * Alles wat het spel met gras doet loopt door een functie (main+0x1493d0c) : soort, plek, straal, kracht en vlaggen. Kleine
 * bomen (Obj_TreeBroadleafLow*) horen daar ook bij. Wat hier door onze eigen wereld gebeurt gaat als GRAS naar de ander, die
 * dezelfde functie op dezelfde plek aanroept.
 *
 * Brandend gras : het spel houdt een raster van cellen van 1,5 m bij. Een cel die vlam vat gaat als bit van een tegel (8 x 8
 * cellen) mee in BRND ; de ander steekt dezelfde cel aan. Zijn spel maakt er dan zelf vlammen, verbrand gras en opwaartse
 * wind van. Een cel brandt maar een keer, dus dat de twee werelden elkaar melden maakt het vuur niet dubbel.
 *
 * Niets wordt onthouden : gras groeit terug wanneer het spel dat zelf doet.
 */
namespace coop::grass {

    constexpr unsigned Flag_Grass = 1, Flag_Props = 2, Flag_LowTrees = 4, Flag_Wide = 8, Flag_All = 15;
    constexpr float MaxRadius = 60.0f, MaxPower = 100.0f;
    constexpr std::uint64_t MaxAgeFrames = 60;
    /* De schrijver kan net een beeld verder zijn dan de lezer : dat is vers, niet heel oud. */
    constexpr bool TooOld(std::uint64_t now, std::uint64_t frame) { return now > frame && now - frame > MaxAgeFrames; }

    inline bool KindShared(int kind) { return kind == 1 || kind == 2 || kind == 8; }

    struct Cut {
        coop::session::SpatialScope m_Scope;
        int           m_Kind = 0;
        unsigned      m_Flags = 0;
        float         m_Pos[3] = {};
        float         m_Radius = 0.0f;
        float         m_Power = 0.0f;
        std::uint64_t m_Frame = 0;
    };

    struct Burn {
        coop::session::SpatialScope m_Scope;
        std::int32_t  m_Tile[2] = {}; /* cel >> 3 */
        std::uint32_t m_Bits[2] = {}; /* bit = (z & 7) * 8 + (x & 7) */
        std::uint64_t m_Frame = 0;
    };

    /* Een schrijver en een lezer, zonder slot. */
    template <typename T, std::uint32_t Capacity>
    class Queue {
    public:
        bool Push(const T& c) {
            const auto head = m_Head.load(std::memory_order_relaxed);
            const auto next = (head + 1) % Capacity;
            if (next == m_Tail.load(std::memory_order_acquire))
                return false;
            m_Items[head] = c;
            m_Head.store(next, std::memory_order_release);
            return true;
        }
        bool Pop(T& out) {
            const auto tail = m_Tail.load(std::memory_order_relaxed);
            if (tail == m_Head.load(std::memory_order_acquire))
                return false;
            out = m_Items[tail];
            m_Tail.store((tail + 1) % Capacity, std::memory_order_release);
            return true;
        }

    private:
        T m_Items[Capacity];
        std::atomic<std::uint32_t> m_Head { 0 };
        std::atomic<std::uint32_t> m_Tail { 0 };
    };

    inline Queue<Cut, 64>  g_CutOut, g_CutIn;
    inline Queue<Burn, 64> g_BurnOut, g_BurnIn;
    inline std::atomic<std::uint64_t> g_GameFrame { 0 };

    void Install();
    void OnFrame();

}
