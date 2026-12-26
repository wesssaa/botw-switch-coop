#pragma once

#include "minigame_ramp_rules.hpp"
#include "minigame_rules.hpp"

#include <cmath>

/*
 * Vangnet van de minigames : is Link nog op de baan ? Los van de poorten (Runner in minigame_rules.hpp), en ook voor de start en na de
 * finish. De muren om een baan staan in de baan zelf ; dit is voor als hij er toch over- of omheen komt. Proef : tools/test_minigame_bounds.cpp.
 */
namespace coop::minigame_bounds {

    using minigame_rules::Course;
    using minigame_rules::Way;

    enum class Off : int { No, Below, Above, Beside };
    enum class When : int { Before, During, After };       /* bij de start, in de race, voorbij de finish */

    constexpr std::uint64_t PatienceMs = 300;              /* zo lang eruit : terug. Met het neerzetten erbij binnen een seconde. */

    struct Room { float m_Side, m_Up, m_Down; };

    /* Tegenover het dichtstbijzijnde punt van een lijn door count plekken. */
    template <class At> Off Check(At at, int count, const float p[3], const Room& room) {
        float best = 1e18f, flat = 0.0f, up = 0.0f;
        for (int i = 0; i < (count > 1 ? count - 1 : count); i++) {
            const float* a = at(i);
            const float* b = at(count > 1 ? i + 1 : i);
            const float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
            const float n = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            float t = n < 0.01f ? 0.0f : ((p[0] - a[0]) * d[0] + (p[1] - a[1]) * d[1] + (p[2] - a[2]) * d[2]) / n;
            t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
            const float x = p[0] - a[0] - t * d[0], y = p[1] - a[1] - t * d[1], z = p[2] - a[2] - t * d[2];
            if (const float far = x * x + y * y + z * z; far < best)
                best = far, flat = std::hypot(x, z), up = y;
        }
        return count <= 0 ? Off::No : up < -room.m_Down ? Off::Below : up > room.m_Up ? Off::Above : flat > room.m_Side ? Off::Beside : Off::No;
    }

    /* track : onze eigen baan, nullptr als deze minigame in het landschap ligt. */
    inline Off Where(const Course& c, const minigame_ramp_rules::Track* track, When when, const float p[3]) {
        const auto gates = [&](int i) { return i == 0 || c.m_Count == 0 ? c.m_Start : c.m_Gates[i - 1].m_Pos; };
        const auto last = [&](int) { return gates(c.m_Count); };
        /* Zweven : tussen de platforms ligt geen baan, dus langs de poorten ; ervoor en erna op het platform. */
        if (track != nullptr && c.m_Way == Way::Fly)
            return when == When::Before ? Check(gates, 1, p, { 14.0f, 10.0f, 5.0f })
                : when == When::After ? Check(last, 1, p, { c.m_Gates[c.m_Count - 1].m_Rest + 2.0f, 25.0f, 9.0f })
                : Check(gates, c.m_Count + 1, p, { c.m_Off, 45.0f, 25.0f });
        if (track != nullptr) {
            const Room room = c.m_Way == Way::Slide ? Room { track->m_Half + 4.0f, 18.0f, 6.0f }   /* de kanten zijn 5,5 m hoog, en hij springt */
                : c.m_Way == Way::Climb ? Room { track->m_Half + 4.0f, 10.0f, 6.0f } : Room { track->m_Half + 3.0f, 8.0f, 3.0f };
            /* Het remvlak achter de finish van de surfbaan is breder dan de baan zelf. */
            Room here = room;
            if (c.m_Way == Way::Slide && c.m_Count > 0 && minigame_rules::Flat(c.m_Gates[c.m_Count - 1].m_Pos, p) < 45.0f)
                here.m_Side = std::fmax(here.m_Side, c.m_Gates[c.m_Count - 1].m_Half + 4.0f);
            return Check([&](int i) { return track->m_Point[i]; }, track->m_Points, p, here);
        }
        if (c.m_Way == Way::Shoot || when == When::Before)
            return Check(gates, 1, p, { 40.0f, 30.0f, 30.0f });
        return when == When::After ? Check(last, 1, p, { 80.0f, 40.0f, 40.0f }) : Check(gates, c.m_Count + 1, p, { c.m_Off + 10.0f, 60.0f, 60.0f });
    }

}
