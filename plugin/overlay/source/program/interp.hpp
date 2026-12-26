#pragma once

#include <cmath>
#include <cstdint>

/*
 * Rekenwerk voor de vloeiende beweging van de partner : vertraging kiezen, kort vooruitrekenen en
 * zacht terug naar de echte baan. Zonder afhankelijkheden, zodat het op de pc te testen is.
 */
namespace coop::interp {

    constexpr float MinDelayMs = 40.0f, MaxDelayMs = 150.0f;
    constexpr float MaxAheadMs = 60.0f;
    constexpr float MaxAheadM = 0.15f; /* meer gaf in de simulatie een stapje terug bij het stoppen */
    /* Een oudere module meldt stilstand pas na ~100 ms (en zendt ~20x/s) : dan niet vooruitrekenen. */
    constexpr float MaxPaceForAheadMs = 45.0f;

    /* Ontvangstritme van bewegende poses. */
    struct Pace {
        float m_IntervalMs = 50.0f;
        float m_JitterMs = 15.0f;
        bool  m_Moving = false;
    };

    inline float Distance(const float a[3], const float b[3]) {
        const float x = b[0] - a[0], y = b[1] - a[1], z = b[2] - a[2];
        return std::sqrt(x * x + y * y + z * z);
    }

    /* Bij stilstand komt er 10x/s een pose : die telt niet mee. */
    inline void Feed(Pace& p, float movedM, std::uint64_t gapMs) {
        const bool moving = movedM > 0.01f;
        if (moving && p.m_Moving && gapMs <= 250) {
            const float gap = static_cast<float>(gapMs);
            p.m_JitterMs += (std::fabs(gap - p.m_IntervalMs) - p.m_JitterMs) * 0.1f;
            p.m_IntervalMs += (gap - p.m_IntervalMs) * 0.1f;
        }
        p.m_Moving = moving;
    }

    inline float TargetDelay(const Pace& p) {
        const float d = p.m_IntervalMs + 2.0f * p.m_JitterMs;
        return d < MinDelayMs ? MinDelayMs : d > MaxDelayMs ? MaxDelayMs : d;
    }

    /* Per beeld een klein stapje : een sprong in de vertraging zou de pop laten schokken. */
    inline float StepDelay(float now, float target) {
        if (target > now)
            return target - now > 2.0f ? now + 2.0f : target;
        return now - target > 0.5f ? now - 0.5f : target;
    }

    /* Teleport binnen dezelfde wereld : zo hard gaat niets, dus geen beweging om te tonen of tussen te mengen. */
    constexpr bool Jumped(float meters, std::uint64_t ms) {
        return meters > 5.0f && meters * 1000.0f > 100.0f * static_cast<float>(ms);
    }
    static_assert(Jumped(300.0f, 150) && !Jumped(4.0f, 1) && !Jumped(30.0f, 1000));

    struct Point {
        float m_Pos[3] = {};
        std::uint64_t m_TimeMs = 0;
    };

    /*
     * Positie op tijdstip t na het laatste punt c (a, b, c : oud naar nieuw). Geeft onwaar en precies c
     * bij stilstand, afremmen, een scherpe bocht, een teleport of een onregelmatig ritme.
     */
    inline bool Ahead(const Point& a, const Point& b, const Point& c, std::uint64_t t, float paceMs, float out[3]) {
        for (int i = 0; i < 3; i++)
            out[i] = c.m_Pos[i];
        if (t <= c.m_TimeMs || paceMs > MaxPaceForAheadMs || b.m_TimeMs <= a.m_TimeMs || c.m_TimeMs <= b.m_TimeMs)
            return false;
        const auto span = c.m_TimeMs - a.m_TimeMs;
        if (span < 30 || span > 200)
            return false;
        const float d1 = Distance(a.m_Pos, b.m_Pos), d2 = Distance(b.m_Pos, c.m_Pos);
        const float speed = (d1 + d2) * 1000.0f / static_cast<float>(span);
        if (d1 < 0.02f || d2 < 0.7f * d1 || speed < 1.0f || speed > 40.0f)
            return false;
        float dot = 0.0f;
        for (int i = 0; i < 3; i++)
            dot += (b.m_Pos[i] - a.m_Pos[i]) * (c.m_Pos[i] - b.m_Pos[i]);
        if (dot < 0.95f * d1 * d2)
            return false;
        float ms = static_cast<float>(t - c.m_TimeMs);
        if (ms > MaxAheadMs)
            ms = MaxAheadMs;
        ms *= 1.0f - ms / (2.0f * MaxAheadMs); /* uitdovend : hooguit 30 ms aan afstand */
        float k = ms / static_cast<float>(span);
        if (k * (d1 + d2) > MaxAheadM)
            k = MaxAheadM / (d1 + d2);
        const float dx = c.m_Pos[0] - a.m_Pos[0], dy = c.m_Pos[1] - a.m_Pos[1], dz = c.m_Pos[2] - a.m_Pos[2];
        out[0] += dx * k;
        out[2] += dz * k;
        /* Hoogte alleen op een helling, niet bij springen of vallen (anders door de grond bij het landen). */
        if (dy * dy < 0.36f * (dx * dx + dz * dz))
            out[1] += dy * k;
        return true;
    }

    /* Verschil tussen vooruitgerekend en echt, in enkele beelden weggewerkt in plaats van een sprong. */
    struct Blend {
        float m_Off[3] = {};

        void Reset() { m_Off[0] = m_Off[1] = m_Off[2] = 0.0f; }
        void Start(const float shown[3], const float real[3]) {
            if (Distance(real, shown) > 1.0f) {
                Reset();
                return;
            }
            for (int i = 0; i < 3; i++)
                m_Off[i] = shown[i] - real[i];
        }
        void Apply(float pos[3]) {
            for (int i = 0; i < 3; i++) {
                pos[i] += m_Off[i];
                m_Off[i] *= 0.65f;
            }
        }
    };

}
