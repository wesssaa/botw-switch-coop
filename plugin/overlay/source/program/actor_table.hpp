#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

/*
 * Wat de mod van elke acteur uit de lijst van het spel onthoudt : staat hij er nu in, stond hij er bij de vorige meting in, en
 * welke naamproeven (ForEachNamedActor) hij doorstaat. Zuivere code ; nagerekend door tools/test_actor_table.cpp.
 *
 * Vervangt het sorteren van de hele lijst in elk beeld (0,1 ms bij 379 acteurs) en het aflopen ervan voor elke IsActorListed.
 * Een acteur is dezelfde als zijn adres, zijn volgnummer (BaseProc::mId) en de eerste acht letters van zijn naam gelijk zijn ;
 * anders begint zijn plek opnieuw. Raakt de tabel vol, dan zegt Sure() dat : de beller loopt dan zelf de lijst af.
 */
namespace coop {

    template<std::size_t Size, std::size_t Reach = 16>
    class ActorTable {
        static_assert(Size != 0 && (Size & (Size - 1)) == 0);

    public:
        static constexpr std::uint16_t NoSlot = 0xffff;
        static_assert(Size < NoSlot);

        struct Slot {
            std::uintptr_t m_Actor = 0;
            std::uint64_t  m_Head = 0;   /* eerste acht letters van de naam */
            std::uint64_t  m_Known = 0;  /* naamproeven die al gedaan zijn, een bit per proef */
            std::uint64_t  m_Yes = 0;    /* ... en wat eruit kwam */
            std::uint32_t  m_Id = 0;
            std::uint32_t  m_Round = 0;  /* laatste meting waarin hij in de lijst stond */
        };

        /* Begin van een meting van de lijst. */
        void Begin() {
            if (++m_Round < 2) { /* eerste keer, of na vier miljard metingen rond */
                for (Slot& s : m_Slots)
                    s = Slot {};
                m_Round = 2;
            }
            m_Full = false;
        }

        /* Stond hij in de vorige meting (of al in deze) ? Onwaar mag altijd : dan vraagt de beller het geheugen na. */
        bool WasListed(std::uintptr_t actor) const {
            const Slot* s = Find(actor);
            return s != nullptr && s->m_Round + 1 >= m_Round;
        }

        /* Hij staat in de lijst. id 0 : volgnummer onbekend, dan wordt er niets over zijn naam onthouden. */
        std::uint16_t Add(std::uintptr_t actor, std::uint32_t id, const char* name) {
            Slot* s = const_cast<Slot*>(Find(actor));
            for (std::size_t i = 0; s == nullptr && i < Reach; i++)
                if (Slot& free = m_Slots[At(actor, i)]; free.m_Actor == 0 || free.m_Round + 1 < m_Round)
                    s = &free;
            if (s == nullptr) {
                m_Full = true;
                return NoSlot;
            }
            std::uint64_t head = 0;
            if (name != nullptr)
                std::memcpy(&head, name, sizeof(head)); /* een vaste buffer van 64 letters */
            if (s->m_Actor != actor || s->m_Id != id || s->m_Head != head || id == 0) {
                s->m_Actor = actor;
                s->m_Id = id;
                s->m_Head = head;
                s->m_Known = s->m_Yes = 0;
            }
            s->m_Round = m_Round;
            return static_cast<std::uint16_t>(s - m_Slots);
        }

        /* Alles uit deze meting staat erin : Listed is dan het hele antwoord. */
        bool Sure() const { return !m_Full; }
        bool Listed(std::uintptr_t actor) const {
            const Slot* s = Find(actor);
            return s != nullptr && s->m_Round == m_Round;
        }

        /* Doorstaat deze naam proef nr. bit ? Een keer nagegaan, daarna onthouden. */
        bool Passes(std::uint16_t slot, int bit, bool (*wanted)(const char*), const char* name) {
            if (slot == NoSlot || bit < 0 || bit >= 64)
                return wanted(name);
            Slot& s = m_Slots[slot];
            const std::uint64_t mask = 1ull << bit;
            if ((s.m_Known & mask) == 0) {
                s.m_Known |= mask;
                if (wanted(name))
                    s.m_Yes |= mask;
            }
            return (s.m_Yes & mask) != 0;
        }

    private:
        static std::size_t At(std::uintptr_t actor, std::size_t i) {
            return (static_cast<std::size_t>((static_cast<std::uint64_t>(actor) >> 4) * 0x9e3779b97f4a7c15ull >> 40) + i) & (Size - 1);
        }

        /* Een plek wordt nooit leeg, alleen overgenomen : na een lege plek komt niets meer. */
        const Slot* Find(std::uintptr_t actor) const {
            if (actor == 0)
                return nullptr;
            for (std::size_t i = 0; i < Reach; i++) {
                const Slot& s = m_Slots[At(actor, i)];
                if (s.m_Actor == actor)
                    return &s;
                if (s.m_Actor == 0)
                    return nullptr;
            }
            return nullptr;
        }

        Slot m_Slots[Size] {};
        std::uint32_t m_Round = 1;
        bool m_Full = false;
    };

}
