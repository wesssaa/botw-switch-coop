#pragma once

#include <cstdint>

/*
 * Wanneer mag het aftellen beginnen, gezien het bord en de spelleider (minigame_signs.cpp) ? Iedereen moet ze kunnen lezen. Los van het
 * spel, getest in tools/test_minigame_signs.cpp.
 */
namespace coop::minigame_signs {

    constexpr std::uint64_t ChanceMs = 5000;       /* zo lang staan ze er minstens, voor het aftellen begint */
    constexpr std::uint64_t LateMs = 25000;        /* komen ze dan nog niet, dan zonder : nooit blijven hangen */
    constexpr std::uint64_t NearMs = 60000;        /* zo lang mag iemand er vlakbij blijven staan : de anderen wachten ook */

    struct Chance {
        std::uint64_t m_ReadyMs = 0;               /* bij de start aangekomen */
        std::uint64_t m_SeenMs = 0;                /* sindsdien is er niets meer waar we op wachten, 0 : nog niet */

        constexpr void Begin(std::uint64_t now) { m_ReadyMs = now, m_SeenMs = 0; }

        /* Elk beeld bij de start. coming : het bord of de spelleider komt er nog aan ; open : er staat een venster ; near : er vlakbij.
           true : nog niet aftellen. */
        constexpr bool Hold(std::uint64_t now, bool coming, bool open, bool near) {
            const std::uint64_t since = now - m_ReadyMs;
            if (m_SeenMs == 0 && (!coming || since >= LateMs))
                m_SeenMs = coming ? now - ChanceMs : now;
            return open || (near && since < NearMs) || m_SeenMs == 0 || (now - m_SeenMs < ChanceMs && since < LateMs + ChanceMs);
        }
    };

}
