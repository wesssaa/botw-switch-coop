#pragma once

#include <cstdint>

/*
 * Kiezen hoeveel je geeft, zonder spelcode : los te testen (tools/test_give_count.cpp). Gebruikt door menu_give.cpp.
 *
 * - Rechts en links : 1 meer of minder. Omhoog en omlaag : 10 meer of minder. Links vanaf 1 springt naar alles.
 * - Vasthouden loopt door, steeds sneller en dan op ronde getallen. Bij 1 en bij alles stopt het.
 * - Een richting die al vaststond toen het kiezen begon, telt pas na loslaten.
 */
namespace coop {

    /* Richtingen als knoppen van HidNpadButton (libnx) : pijltjes 12-15, linker stick 16-19, allebei links, omhoog, rechts, omlaag. */
    constexpr std::uint64_t DpadMask = 0xfull << 12, StickLMask = 0xfull << 16;

    /* De linker stick als een van zijn vier richtingen, of 0. before : de vorige uitkomst, zodat trillen rond de grens niet telt. */
    constexpr std::uint64_t StickDirection(std::int32_t x, std::int32_t y, std::uint64_t before) {
        constexpr std::uint64_t Left = 1ull << 16, Up = 1ull << 17, Right = 1ull << 18, Down = 1ull << 19;
        const std::int32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
        before &= StickLMask;
        if ((ax > ay ? ax : ay) < (before != 0 ? 0x3000 : 0x5000))
            return 0;
        const bool horizontal = (before & (Left | Right)) != 0 ? ax * 2 > ay : before != 0 ? ax > ay * 2 : ax >= ay;
        return horizontal ? (x < 0 ? Left : Right) : (y < 0 ? Down : Up);
    }

    class GiveCount {
    public:
        constexpr void Start(int value, int max) {
            *this = GiveCount {};
            m_Max = max < 1 ? 1 : max;
            m_Value = value < 1 ? 1 : value > m_Max ? m_Max : value;
        }

        constexpr int Value() const { return m_Value; }

        /* Elke padlezing ; waar als het aantal veranderde. */
        constexpr bool Feed(std::uint64_t buttons, std::uint64_t now) {
            const int direction = Direction(buttons);
            if (direction != m_Direction) {
                m_Direction = direction;
                m_Since = now;
                m_Next = now + FirstMs;
                if (direction == 0)
                    m_Ready = true;
                return m_Ready && direction != 0 && Step(1, true);
            }
            if (!m_Ready || direction == 0 || now < m_Next)
                return false;
            m_Next = now + RepeatMs;
            const std::uint64_t held = now - m_Since;
            const bool tens = direction == 10 || direction == -10;
            return Step(held < FastMs ? 1 : tens || held < FasterMs ? 5 : 10, false);
        }

    private:
        static constexpr std::uint64_t FirstMs = 400, RepeatMs = 60, FastMs = 1200, FasterMs = 2200;

        int m_Max = 1, m_Value = 1;
        int m_Direction = -1000;     /* stap van de vastgehouden richting ; 0 : los ; -1000 : nog niets gelezen */
        bool m_Ready = false;
        std::uint64_t m_Since = 0, m_Next = 0;

        static constexpr int Direction(std::uint64_t buttons) {
            const auto bits = (buttons >> 12 | buttons >> 16) & 0xf;
            return (bits & 1) != 0 ? -1 : (bits & 4) != 0 ? 1 : (bits & 2) != 0 ? 10 : (bits & 8) != 0 ? -10 : 0;
        }

        constexpr bool Step(int factor, bool pressed) {
            const int before = m_Value, step = m_Direction * factor;
            if (pressed && m_Direction == -1 && m_Value == 1)
                m_Value = m_Max;
            else if (factor == 1)
                m_Value += step;
            else if (step > 0)
                m_Value = (m_Value / step + 1) * step;
            else
                m_Value = (m_Value - 1) / -step * -step;
            m_Value = m_Value < 1 ? 1 : m_Value > m_Max ? m_Max : m_Value;
            return m_Value != before;
        }
    };

}
