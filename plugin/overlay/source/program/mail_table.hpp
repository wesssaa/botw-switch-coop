#pragma once

#include <cstddef>
#include <cstdint>

/*
 * Post van de relay die niet verloren mag gaan en niet dubbel mag tellen (mail.hpp). Zuivere regels, zonder het spel.
 * Nagerekend door tools/test_mail_table.cpp.
 *
 * Bevestigd wordt er pas als het gevolg in een save staat. Laadt de speler daarvoor een oudere save (doodgaan), dan staat
 * het er niet in en wordt het bericht opnieuw uitgevoerd. Sluit hij het spel, dan stuurt de relay het de volgende keer weer.
 */
namespace coop::mail {

    enum class State : std::uint8_t {
        Free,
        Open,   /* nog uit te voeren */
        Busy,   /* aangenomen door een module, die meldt zelf wanneer het klaar is */
        Done,   /* uitgevoerd, nog niet opgeslagen */
        Acked,  /* staat in een save, bevestigd aan de relay */
    };

    constexpr std::size_t LineSize = 336;

    template <int N>
    class Table {
    public:
        struct Slot {
            std::uint64_t m_Id = 0;
            std::uint64_t m_Order = 0;
            std::uint32_t m_Commits = 0;
            State         m_State = State::Free;
            char          m_Line[LineSize] = {};
        };
        enum class Got { New, Known, AckAgain, Full };

        constexpr Got Receive(std::uint64_t id, const char* line) {
            Slot* slot = nullptr;
            for (Slot& s : m_Slots) {
                if (s.m_State != State::Free && s.m_Id == id)
                    return s.m_State == State::Acked ? Got::AckAgain : Got::Known;
                /* Liefst een vrije plek, anders de oudste bevestigde. */
                if (s.m_State == State::Free ? slot == nullptr || slot->m_State != State::Free
                                             : s.m_State == State::Acked && (slot == nullptr || (slot->m_State == State::Acked && s.m_Order < slot->m_Order)))
                    slot = &s;
            }
            if (slot == nullptr)
                return Got::Full;
            slot->m_Id = id;
            slot->m_Order = ++m_Order;
            slot->m_State = State::Open;
            std::size_t i = 0;
            for (; line[i] != '\0' && i + 1 < LineSize; i++)
                slot->m_Line[i] = line[i];
            slot->m_Line[i] = '\0';
            return Got::New;
        }

        /* Oudste open bericht na `after` (volgorde van binnenkomst) ; nullptr als er geen is. */
        constexpr Slot* NextOpen(std::uint64_t after) {
            Slot* first = nullptr;
            for (Slot& s : m_Slots)
                if (s.m_State == State::Open && s.m_Order > after && (first == nullptr || s.m_Order < first->m_Order))
                    first = &s;
            return first;
        }

        constexpr Slot* Find(std::uint64_t id) {
            for (Slot& s : m_Slots)
                if (s.m_State != State::Free && s.m_Id == id)
                    return &s;
            return nullptr;
        }

        constexpr void Done(std::uint64_t id, std::uint32_t commits) {
            if (Slot* s = Find(id); s != nullptr && s->m_State != State::Acked) {
                s->m_State = State::Done;
                s->m_Commits = commits;
            }
        }

        /* Uitgevoerd en daarna opgeslagen : het id om te bevestigen, 0 als er geen is. */
        constexpr std::uint64_t TakeSaved(std::uint32_t commits) {
            for (Slot& s : m_Slots)
                if (s.m_State == State::Done && s.m_Commits != commits) {
                    s.m_State = State::Acked;
                    return s.m_Id;
                }
            return 0;
        }

        /* Een save geladen : wat nog niet opgeslagen was, staat daar niet in. */
        constexpr int Loaded() {
            int again = 0;
            for (Slot& s : m_Slots)
                if (s.m_State == State::Done) {
                    s.m_State = State::Open;
                    again++;
                }
            return again;
        }

    private:
        Slot m_Slots[N];
        std::uint64_t m_Order = 0;
    };

}
