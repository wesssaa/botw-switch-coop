#pragma once

#include <cstdint>

/*
 * Een knop ingedrukt houden, zonder spelcode : los te testen (tools/test_hold_button.cpp). Gebruikt voor de linker stick
 * (warp.cpp) en de rechter stick (tpa.cpp).
 *
 * - Een korte hapering telt niet als loslaten : mist de knop een paar beelden, dan loopt het houden door.
 * - De tijd telt per lezing, hooguit MaxStepMs : een laadscherm midden in een druk maakt er geen lang houden van.
 */
namespace coop {

    class HoldButton {
    public:
        static constexpr std::uint64_t HoldMs = 1500;
        static constexpr std::uint64_t LongMs = 350;  /* vanaf hier is het houden, geen klik meer */

        enum class Event { None, Long, Fired, Released };

        constexpr Event Feed(bool down, std::uint64_t now) {
            if (down) {
                if (!m_Active) {
                    *this = HoldButton {};
                    m_Active = true;
                    m_LastDown = now;
                    return Event::None;
                }
                const std::uint64_t before = m_Held, step = now - m_LastDown;
                m_Held += step < MaxStepMs ? step : MaxStepMs;
                m_LastDown = now;
                m_Ups = 0;
                if (!m_Fired && m_Held >= HoldMs) {
                    m_Fired = true;
                    return Event::Fired;
                }
                return before < LongMs && m_Held >= LongMs ? Event::Long : Event::None;
            }
            /* Minstens twee lezingen los : na een stilstaand beeld bewijst een enkele lezing niets. */
            if (!m_Active || ++m_Ups < 2 || now - m_LastDown < (m_Held < LongMs ? ClickGapMs : HoldGapMs))
                return Event::None;
            m_Active = false;
            return Event::Released;
        }

        constexpr bool Active() const { return m_Active; }
        constexpr bool Fired() const { return m_Fired; }          /* ook nog na Released */
        constexpr std::uint64_t HeldMs() const { return m_Held; } /* idem */

    private:
        static constexpr std::uint64_t MaxStepMs = 250;
        static constexpr std::uint64_t ClickGapMs = 80, HoldGapMs = 300;

        bool m_Active = false, m_Fired = false;
        int m_Ups = 0;
        std::uint64_t m_LastDown = 0, m_Held = 0;
    };

}
