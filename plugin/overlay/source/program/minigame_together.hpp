#pragma once

#include "minigame_rules.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

/*
 * Samen een minigame spelen, zonder spel te testen : tools/test_minigame_together.cpp. Ieder rijdt zijn eigen race op dezelfde baan en
 * meldt hoe ver hij is (MGAME, minigame_rules.hpp) ; niemand wacht op een ander zodra er gestart is.
 *
 *   MGO <partij> <ronde> <ms>   van de server : iedereen staat klaar, over zoveel ms is het START.
 * Een oudere server stuurt dat niet : na OldServerMs telt wie begon zelf af, en de rest volgt hem (Party::Lead en Going).
 */
namespace coop::minigame_together {

    using minigame_rules::Line;
    using minigame_rules::MaxOthers;
    using minigame_rules::NoTime;
    using minigame_rules::Phase;
    using minigame_rules::Status;

    constexpr std::uint64_t OldServerMs = 4000;
    constexpr std::uint64_t LastMs = 120000;       /* zo lang krijgt de rest nog als de eerste binnen is */

    /* Kleding waarmee je sneller klimt (ActorInfo : ClimbSpeed) : de klimset 014 en 083 tot 086, en Ravio's muts 177. */
    inline bool FasterClimb(const char* armor) {
        for (const char* set : { "Armor_014_", "Armor_083_", "Armor_084_", "Armor_085_", "Armor_086_", "Armor_177_" })
            if (std::strncmp(armor, set, 10) == 0)
                return true;
        return false;
    }

    struct Go { std::uint32_t m_Run = 0; int m_Round = 0; std::uint64_t m_At = 0; };

    inline bool ReadGo(const char* line, std::uint64_t now, Go& go) {
        unsigned run = 0, ms = 0;
        int round = 0, end = 0;
        if (std::sscanf(line, "MGO %u %d %u %n", &run, &round, &ms, &end) != 3 || line[end] != '\0' || run == 0 || round < 1 || ms > 60000)
            return false;
        go = { run, round, now + ms };
        return true;
    }

    /* De stand van deze ronde. Een uitslag blijft staan, ook als die speler daarna weggaat of al aan de volgende ronde begint. */
    class Standing {
    public:
        struct Racer { int m_Id = 0; int m_Gate = 0; std::uint32_t m_Ms = 0; bool m_Done = false, m_Gone = false; };

        void Clear() { *this = {}; }

        void Hear(int id, const Status& s, int round, std::uint64_t now) {
            const bool racing = s.m_Round == round && s.m_Phase >= Phase::Go && s.m_Phase <= Phase::Done;
            Racer* r = Find(id);
            if (r == nullptr) {
                if (!racing)
                    return;
                r = Find(0);
                for (Racer& old : m_Racer)
                    if (r == nullptr && old.m_Gone)
                        r = &old;                      /* opnieuw verbonden : een ander nummer */
                if (r == nullptr)
                    return;
                *r = { id };
            }
            if (r->m_Done)
                return;
            /* Weg, of hij begon zelf opnieuw : deze ronde telt voor hem niet meer. */
            r->m_Gone = !racing;
            if (!racing)
                return;
            r->m_Gate = s.m_Gate;
            r->m_Ms = s.m_Ms;
            r->m_Done = s.m_Phase == Phase::Done;
            if (r->m_Done && s.m_Ms != NoTime && m_FirstMs == 0)
                m_FirstMs = now;
        }

        /* Niets meer van hem gehoord. */
        void Lost(int id) {
            if (Racer* r = Find(id); id != 0 && r != nullptr && !r->m_Done)
                r->m_Gone = true;
        }

        const Racer& At(int i) const { return m_Racer[i]; }

        /* Zoveel anderen zijn nog bezig. */
        int Racing() const {
            int n = 0;
            for (const Racer& r : m_Racer)
                n += r.m_Id != 0 && !r.m_Done && !r.m_Gone;
            return n;
        }

        bool First() const { return m_FirstMs != 0; }
        /* De eerste is allang binnen : wie nu nog bezig is, krijgt geen tijd meer. */
        bool Late(std::uint64_t now) const { return m_FirstMs != 0 && now - m_FirstMs >= LastMs; }

        /* Achter de eigen regel aan ; geeft het nieuwe aantal. */
        int Add(Line* lines, int n) const {
            for (const Racer& r : m_Racer)
                if (r.m_Id != 0)
                    lines[n++] = { r.m_Id, 0, r.m_Ms, r.m_Gate, r.m_Done, r.m_Gone };
            return n;
        }

    private:
        Racer* Find(int id) {
            for (Racer& r : m_Racer)
                if (r.m_Id == id)
                    return &r;
            return nullptr;
        }

        Racer m_Racer[MaxOthers];
        std::uint64_t m_FirstMs = 0;
    };

}
