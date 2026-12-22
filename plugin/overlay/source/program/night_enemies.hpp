#pragma once

#include <atomic>
#include <cstdint>

#include "game.hpp"
#include "spatial_scope.hpp"

/*
 * Vijanden die het spel zelf laat opduiken (HashId 0 : skeletten in de nacht, Yiga), gedeeld tussen de spelers.
 *
 * Bericht ESPN <kunstnummer> <naam> <staat> <leven> <matrix 3x4> <scene>, staat 0 weg / 1 er / 2 verslagen. De speler
 * in wiens wereld de vijand opdook is eigenaar en meldt hem 1x per seconde. De ander koppelt hem aan een eigen vijand
 * met dezelfde naam vlakbij, of maakt een kopie (hoogstens night_rules::MaxCopies). Daarna hebben beide acteurs hetzelfde
 * kunstnummer, en doet enemy_life.cpp plaats, leven, animaties en leiding zoals bij kaartvijanden.
 *
 * Standaard uit (night_enemies=1 in botw-coop.txt). Niet getest in het spel.
 */
namespace coop::night_enemies {

    struct Msg {
        std::uint32_t m_Number = 0;
        unsigned      m_State = 0;     /* night_rules::State */
        int           m_Life = 0;
        char          m_Name[48] = {};
        float         m_Mtx[12] = {};
        coop::session::SpatialScope m_Scope;
        std::uint64_t m_TimeMs = 0;    /* tijd van plaatsen in de wachtrij */
    };
    inline constexpr std::uint64_t MaxAgeMs = 2000; /* oudere berichten niet meer versturen */

    /* Een schrijver en een lezer, zonder slot (zoals flags::Queue, maar klein). */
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

    inline Queue g_Outgoing; /* spelthread -> netwerkthread */
    inline Queue g_Incoming; /* netwerkthread -> spelthread */

    /* Spelthread, elk beeld, voor enemy_life::OnFrame. */
    void OnFrame();

    /* Vult het kunstnummer in als deze acteur (HashId 0) er een heeft. Anders false, en info blijft gelijk. Spelthread. */
    bool Number(coop::game::ActorInfo& info);

    /* Kunstnummer (gezien in een ESPN-bericht) waar hier nu geen acteur bij hoort : een bericht erover mag geen plek in de
       tabel van enemy_life innemen. Werkt ook met night_enemies=0. Spelthread. */
    bool KnownWithoutActor(std::uint32_t number);

}
