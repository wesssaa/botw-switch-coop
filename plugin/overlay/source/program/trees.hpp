#pragma once

#include <atomic>
#include <cstdint>

/*
 * Omgehakte bomen gedeeld. Het spel (main 1.9.0, boomobject met vtable main+0x1c71338) maakt bij het omgaan van een
 * boom twee nieuwe acteurs met de naam van de boom plus "_Stump" en "_Trunk". Een nieuwe stronk op de plek van een boom
 * die wij al volgden = omgehakt. Laden of ontladen van een gebied geeft geen nieuwe stronk naast een al gevolgde boom.
 *
 * - melden : TREE <HashId> <valrichting x y z> (0 0 0 = onbekend) ;
 * - ontvangen : met tree_fall=1 valt dezelfde boom hier door de routine van het spel zelf (game::FellTree), dus met
 *   stam en stronk ; anders, of als dat niet kan, wordt hij weggehaald ;
 * - rem : een boom die voor de ander valt of weggaat, wordt nooit gemeld ;
 * - een boom die hier nog niet geladen is, valt zodra hij geladen is, tot KeepMessage of een bloedmaan.
 */
namespace coop::trees {

    struct Msg {
        std::uint32_t m_Hash = 0;
        float         m_Dir[3] = {};
        std::uint64_t m_Frame = 0; /* vanish::g_GameFrame bij het melden */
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
        static constexpr std::uint32_t Capacity = 128; /* de relay geeft hoogstens 100 bomen in een keer (MAX_FELLED) */
        Msg m_Items[Capacity];
        std::atomic<std::uint32_t> m_Head { 0 };
        std::atomic<std::uint32_t> m_Tail { 0 };
    };

    inline Queue g_Outgoing; /* spelthread -> netthread */
    inline Queue g_Incoming; /* netthread -> spelthread */

    /* Bij het laden : leest (en geeft door) de valrichting. */
    void Install();

    /* Spelthread, elk beeld, voor vanish::OnFrame. */
    void OnFrame();

    /* Spelthread : alles groeit weer aan, wachtende meldingen vervallen. */
    void OnBloodMoon();

}
