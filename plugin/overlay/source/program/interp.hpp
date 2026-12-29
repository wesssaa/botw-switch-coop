#pragma once

#include <cmath>
#include <cstdint>

/*
 * Rekenwerk voor de vloeiende beweging van de partner : vertraging kiezen, kort vooruitrekenen en
 * zacht terug naar de echte baan. Zonder afhankelijkheden, zodat het op de pc te testen is.
 */
namespace coop::interp {

    constexpr float MinDelayMs = 40.0f, MaxDelayMs = 150.0f, MaxStampedDelayMs = 180.0f;
    constexpr float MaxAheadMs = 60.0f;
    constexpr float MaxAheadM = 0.15f; /* meer gaf in de simulatie een stapje terug bij het stoppen */
    /* Een oudere module meldt stilstand pas na ~100 ms (en zendt ~20x/s) : dan niet vooruitrekenen. */
    constexpr float MaxPaceForAheadMs = 45.0f;
    /* Met PT weten we wanneer elke pose gold : ook bij een partner op 15 beelden/s. */
    constexpr float MaxStampedPaceForAheadMs = 70.0f;

    /* Ontvangstritme van bewegende poses. */
    struct Pace {
        float m_IntervalMs = 50.0f;
        float m_JitterMs = 15.0f;
        bool  m_Moving = false;
        bool  m_Stamped = false;  /* de partner stuurt mee wanneer elke pose gold (Stamp) */
        float m_LateMs = 20.0f;   /* dan : zo laat komt een pose binnen, vergeleken met de snelste */
    };

    /*
     * Tijd van de pose zelf (regel PT, klok van de partner in ms) in plaats van het moment van aankomst. Aankomst verspringt per pose
     * 10 tot 30 ms (twee netwerkdraden die elk om de paar ms kijken, en de lijn) : daarmee getekend liep de partner steeds even te
     * snel en te langzaam. De snelste pose bepaalt het verschil tussen de klokken ; dat kruipt langzaam mee als de lijn trager wordt.
     */
    struct Stamp {
        bool          m_Known = false;
        std::uint32_t m_Last = 0;
        double        m_Sent = 0.0, m_Offset = 0.0, m_Shown = 0.0;

        /* Onwaar : dezelfde pose nog eens (het spel van de partner stond stil), niets nieuws om te tonen. */
        bool Map(std::uint32_t sent, std::uint64_t nowMs, std::uint64_t& shown, float& late) {
            const double now = static_cast<double>(nowMs);
            const auto step = static_cast<std::int32_t>(sent - m_Last);
            if (m_Known && step == 0)
                return false;
            const double raw = now - (m_Sent + step);
            if (!m_Known || step < 0 || step > 5000 || std::fabs(raw - m_Offset) > 1000.0) {
                m_Known = true;
                m_Sent = 0.0;
                m_Offset = m_Shown = now;
            } else {
                m_Sent += step;
                const double off = raw - m_Offset;
                m_Offset += off < -3.0 ? -3.0 : off < 0.05 ? off : 0.05;
                const double at = m_Sent + m_Offset;
                m_Shown = at > now ? now : at <= m_Shown ? m_Shown + 1.0 : at;
                if (m_Shown > now)
                    m_Shown = now;
            }
            m_Last = sent;
            shown = static_cast<std::uint64_t>(m_Shown);
            late = static_cast<float>(now - m_Shown);
            return true;
        }
    };

    /*
     * Gelijkmatige klok per spelbeeld. Het moment waarop onze code in een beeld draait verspringt 5 tot 15 ms, maar het spel verplaatst
     * alles een vaste stap per beeld en het scherm toont de beelden op vaste tijden : de ruwe klok maakt een gelijke beweging ongelijk.
     * De klok loopt per beeld de gemiddelde beeldtijd door en kruipt naar de echte tijd toe ; na een hapering haalt hij in een paar
     * beelden in, in plaats van in een sprong. Zowel voor het tijdstip van onze eigen pose als voor het tonen van de partner.
     */
    struct SteadyClock {
        double m_Last = 0.0, m_Shown = 0.0, m_Frame = 33.3;

        double Step(double now) {
            const double dt = now - m_Last;
            m_Last = now;
            if (m_Shown == 0.0 || dt < 0.0 || dt > 400.0 || std::fabs(now - m_Shown) > 250.0)
                return m_Shown = now;
            /* Een enkele uitschieter (hapering) hoort niet in het gemiddelde ; een nieuwe beeldsnelheid wel. */
            const double off = dt - m_Frame;
            m_Frame += (off > 12.0 ? 12.0 : off < -12.0 ? -12.0 : off) * 0.1;
            m_Shown += m_Frame;
            const double error = now - m_Shown, most = 0.35 * m_Frame;
            const double fix = error * 0.12;
            m_Shown += fix > most ? most : fix < -most ? -most : fix;
            return m_Shown;
        }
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

    /* Snel omhoog bij een late pose, langzaam terug : een enkele uitschieter telt een paar seconden mee. */
    inline void FeedLate(Pace& p, float lateMs) {
        p.m_Stamped = true;
        p.m_LateMs += (lateMs - p.m_LateMs) * (lateMs > p.m_LateMs ? 0.3f : 0.02f);
    }

    inline float TargetDelay(const Pace& p) {
        if (p.m_Stamped) {
            const float d = p.m_IntervalMs + p.m_JitterMs + p.m_LateMs + 5.0f;
            return d < MinDelayMs ? MinDelayMs : d > MaxStampedDelayMs ? MaxStampedDelayMs : d;
        }
        const float d = p.m_IntervalMs + 2.0f * p.m_JitterMs;
        return d < MinDelayMs ? MinDelayMs : d > MaxDelayMs ? MaxDelayMs : d;
    }

    /* Per beeld een klein stapje : een sprong in de vertraging zou de pop laten schokken. */
    inline float StepDelay(float now, float target) {
        if (target > now)
            return target - now > 1.0f ? now + 1.0f : target;
        return now - target > 0.2f ? now - 0.2f : target;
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
    inline bool Ahead(const Point& a, const Point& b, const Point& c, double t, float paceMs, float out[3],
                      float maxPaceMs = MaxPaceForAheadMs) {
        for (int i = 0; i < 3; i++)
            out[i] = c.m_Pos[i];
        if (t <= static_cast<double>(c.m_TimeMs) || paceMs > maxPaceMs || b.m_TimeMs <= a.m_TimeMs || c.m_TimeMs <= b.m_TimeMs)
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
        float ms = static_cast<float>(t - static_cast<double>(c.m_TimeMs));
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

    /* Hoe gelijkmatig loopt de partner op ons scherm (voor het logboek) : stap per beeld vergeleken met het gemiddelde van vlak ervoor. */
    struct Smooth {
        float m_Prev[3] = {}, m_Mean = 0.0f;
        int m_Run = 0, m_Frames = 0, m_Uneven = 0, m_Still = 0;
        float m_Off = 0.0f;

        void Add(const float pos[3]) {
            const float step = Distance(m_Prev, pos);
            for (int i = 0; i < 3; i++)
                m_Prev[i] = pos[i];
            if (step > 3.0f || (m_Mean < 0.03f && m_Run >= 15)) { /* teleport of (bijna) stil : opnieuw beginnen */
                m_Run = 0;
                m_Mean = step > 3.0f ? 0.0f : step;
                return;
            }
            if (++m_Run >= 15 && m_Mean >= 0.03f) {
                const float part = step / m_Mean;
                m_Frames++;
                m_Uneven += part < 0.6f || part > 1.5f;
                m_Still += part < 0.05f;
                m_Off += part > 1.0f ? part - 1.0f : 1.0f - part;
            }
            m_Mean += (step - m_Mean) * 0.15f;
        }
        void Clear() { m_Frames = m_Uneven = m_Still = 0; m_Off = 0.0f; }
    };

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
