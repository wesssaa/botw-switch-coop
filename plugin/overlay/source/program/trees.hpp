#pragma once

#include <atomic>
#include <cstdint>

/*
 * Omgehakte bomen gedeeld. Het spel (main 1.9.0, boomobject met vtable main+0x1c71338) maakt bij het omgaan van een
 * boom twee nieuwe acteurs met de naam van de boom plus "_Stump" en "_Trunk". Een nieuwe stronk op de plek van een boom
 * die wij al volgden = omgehakt. Laden of ontladen van een gebied geeft geen nieuwe stronk naast een al gevolgde boom.
 *
 * - melden : TREE <HashId> <valrichting x y z> ; gaf het spel geen richting, dan kiezen wij er een ;
 * - de ander dichtbij : dezelfde boom valt daar door de routine van het spel zelf, dezelfde kant op (game::FellTree) ;
 *   lukt dat niet binnen FallTimeout, dan gaat hij weg ;
 * - omgehakt blijft omgehakt, voor allebei : elke gemelde boom, ook de eigen, staat in een lijst. Een boom uit de lijst die
 *   (weer) geladen wordt, na doodgaan, laden, teleporteren of van ver, gaat meteen weg, zonder val. De relay bewaart de
 *   lijst en geeft hem bij elke STATE opnieuw. Fruit dat aan zo'n boom hing gaat mee ;
 * - de lijst wordt gewist bij een bloedmaan, zoals het spel zelf dan alles terugzet ;
 * - TRNK <HashId van de boom> : zijn stam is kapot, de ander haalt de zijne weg ; de houtbundels gaan als gewone
 *   voorwerpen op de grond naar de ander (weapons::ShareFromWorld), dus een keer op te pakken.
 */
namespace coop::trees {

    struct Msg {
        std::uint32_t m_Hash = 0;  /* 0 van de relay (niet m_Live) : lijst leegmaken */
        float         m_Dir[3] = {};
        bool          m_Live = false;  /* gebeurt nu bij de partner ; anders uit de lijst van de relay */
        bool          m_Trunk = false; /* TRNK : de stam van deze boom is kapot */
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
        static constexpr std::uint32_t Capacity = 256; /* de relay geeft hoogstens 100 regels in een keer (STATE_BATCH) */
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

}
