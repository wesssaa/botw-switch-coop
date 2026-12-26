#pragma once

#include <atomic>
#include <cstdint>

#include "spatial_scope.hpp"

/*
 * Vogels, vissen, insecten, eekhoorns en los rondgestrooide bosdieren voor alle spelers (schakelaar config::g_Critters).
 *
 * Met kaartnummer staat hetzelfde dier al bij iedereen. Alleen het einde gaat over de lijn : gevangen, gedood of weggevlucht. Dan
 * verdwijnt het bij de ander ook, tot hij het gebied opnieuw laadt (gevangen en gedood lopen daarnaast via de vlag, objects.cpp).
 *
 * Los rondgestrooid : het spel kiest het aantal met zijn algemene toeval (main+0xb12a64), op plekken rond de speler terwijl die
 * loopt. Een vast zaad zoals bij de wilde paarden, die vaste punten op de kaart hebben, kan dus niet. In plaats daarvan een eigen
 * korte lijst, los van de vijanden : wie het dier heeft meldt het elke 2 s, de ander koppelt het aan een eigen dier met dezelfde
 * naam vlakbij of maakt een kopie (hoogstens 6). Daarna loopt het bij ieder zijn eigen weg ; de plek wordt niet bijgestuurd.
 *
 * Bericht ANML <nummer> <naam> <staat> <x> <y> <z> <scene> (critter_rules::State). Een oudere plugin of server negeert het.
 * Alleen in de open wereld. Niets hiervan komt in de save. Niet getest in het spel.
 */
namespace coop::critters {

    struct Msg {
        std::uint32_t m_Number = 0;
        unsigned      m_State = 0;
        char          m_Name[32] = {};
        float         m_Pos[3] = {};
        coop::session::SpatialScope m_Scope;
        std::uint64_t m_TimeMs = 0; /* tijd van plaatsen in de wachtrij */
    };
    inline constexpr std::uint64_t MaxAgeMs = 2000;

    /* Een schrijver en een lezer, zonder slot (zoals night_enemies::Queue). */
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
        static constexpr std::uint32_t Capacity = 128;
        Msg m_Items[Capacity];
        std::atomic<std::uint32_t> m_Head { 0 };
        std::atomic<std::uint32_t> m_Tail { 0 };
    };

    inline Queue g_Outgoing; /* spelthread -> netwerkthread */
    inline Queue g_Incoming; /* netwerkthread -> spelthread */

    /* Spelthread, elk beeld. */
    void OnFrame();

}
