#pragma once

#include <cstdint>

/*
 * Bomen die omgehakt horen te zijn en volgens het spel al vallen, maar blijven staan : niet meer te kappen, want voor het spel
 * zijn ze al om. Een gewone val duurt hooguit een paar seconden ; wie er na StuckFrames nog staat, mag weg (trees.cpp).
 */
namespace coop::trees {

    class StuckTrees {
    public:
        static constexpr std::uint64_t StuckFrames = 300; /* ~10 s */
        static constexpr std::uint64_t GapFrames = 30;    /* langer niet gezien : opnieuw beginnen met tellen */

        /* Deze ronde gezien ; waar : staat er al te lang. */
        constexpr bool See(std::uint32_t hash, std::uint64_t frame) {
            Slot* use = &m_Slots[0];
            for (Slot& s : m_Slots) {
                if (s.m_Hash == hash && frame - s.m_Seen <= GapFrames) {
                    s.m_Seen = frame;
                    return frame - s.m_Since >= StuckFrames;
                }
                if (s.m_Seen < use->m_Seen)
                    use = &s;
            }
            if (use->m_Hash == 0 || frame - use->m_Seen > GapFrames)
                *use = Slot { hash, frame, frame }; /* alles bezet : een volgende ronde */
            return false;
        }

        constexpr void Clear() {
            for (Slot& s : m_Slots)
                s = Slot {};
        }

    private:
        struct Slot {
            std::uint32_t m_Hash = 0;
            std::uint64_t m_Since = 0;
            std::uint64_t m_Seen = 0;
        };
        Slot m_Slots[32] = {};
    };

}
