#pragma once

#include <cmath>
#include <cstdint>
#include <initializer_list>

/* Geometrie des coups entre joueurs (pvp.cpp), sans dependance au jeu : essais dans tools/test_pvp_geom.cpp. */
namespace coop::pvp::geom {

    /* Corps du partenaire : capsule verticale (pieds + 0,3 m a pieds + 1,5 m), rayon 0,55 m. */
    constexpr float BodyLow = 0.3f, BodyHigh = 1.5f, BodyRadius = 0.55f;
    /* Pijl : smaller dan het lichaam hierboven (0,4 m) ; een pijl op 0,5 m naast de partner zag er in de test als mis uit. */
    constexpr float ArrowExtra = -0.05f; /* 0,50 m : -0,15 liet een pijl op 0,45 m als mis tellen (speltest 21-12-2026) */

    constexpr float Clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

    /* Distance minimale entre les segments p0-p1 et q0-q1 (Ericson, Real-Time Collision Detection, 5.1.9). */
    constexpr float SegmentDistance(const float p0[3], const float p1[3], const float q0[3], const float q1[3]) {
        float d1[3], d2[3], r[3];
        for (int i = 0; i < 3; i++) {
            d1[i] = p1[i] - p0[i];
            d2[i] = q1[i] - q0[i];
            r[i] = p0[i] - q0[i];
        }
        auto dot = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        const float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
        float s = 0.0f, t = 0.0f;
        if (a <= 1e-6f && e <= 1e-6f) {
            s = t = 0.0f;
        } else if (a <= 1e-6f) {
            t = Clamp01(f / e);
        } else {
            const float c = dot(d1, r);
            if (e <= 1e-6f) {
                s = Clamp01(-c / a);
            } else {
                const float b = dot(d1, d2), denom = a * e - b * b;
                s = denom > 1e-6f ? Clamp01((b * f - c * e) / denom) : 0.0f;
                t = (b * s + f) / e;
                if (t < 0.0f) {
                    t = 0.0f;
                    s = Clamp01(-c / a);
                } else if (t > 1.0f) {
                    t = 1.0f;
                    s = Clamp01((b - c) / a);
                }
            }
        }
        float dx = 0.0f;
        for (int i = 0; i < 3; i++) {
            const float v = (p0[i] + d1[i] * s) - (q0[i] + d2[i] * t);
            dx += v * v;
        }
        return std::sqrt(dx);
    }

    /* Le trajet from -> to entre-t-il dans le corps du partenaire (pieds en feet) ? */
    constexpr bool CrossesBody(const float from[3], const float to[3], const float feet[3], float extra) {
        const float lo[3] = { feet[0], feet[1] + BodyLow, feet[2] };
        const float hi[3] = { feet[0], feet[1] + BodyHigh, feet[2] };
        return SegmentDistance(from, to, lo, hi) <= BodyRadius + extra;
    }

    /* Waar een slag raakt, gezien vanuit Link : hoeken in graden (0 vooruit, plus links, min rechts) en hoeveel hoger of lager de
       voeten van de ander mogen staan. */
    struct Arc {
        float m_FromDeg = 0.0f, m_ToDeg = 0.0f;
        float m_Low = -1.6f, m_High = 1.8f;
    };

    /* Plek van de ander in het vlak van Link : links en vooruit. left en forward : kolom 0 en 2 van zijn matrix, (x, z). */
    inline bool Local(const float me[3], const float left[2], const float forward[2], const float feet[3], float& side, float& ahead) {
        const float ll = std::sqrt(left[0] * left[0] + left[1] * left[1]), fl = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1]);
        if (ll < 1e-3f || fl < 1e-3f)
            return false;
        const float dx = feet[0] - me[0], dz = feet[2] - me[2];
        side = (dx * left[0] + dz * left[1]) / ll;
        ahead = (dx * forward[0] + dz * forward[1]) / fl;
        return true;
    }

    /* Raakt het wapen hem ? Binnen het bereik (plus zijn lichaam), op hoogte, en in de hoek die het wapen doorloopt ; de breedte van
       zijn lichaam telt mee, dus van dichtbij is de hoek ruimer. */
    inline bool InArc(const float me[3], const float left[2], const float forward[2], const float feet[3], float reach, const Arc& arc) {
        const float dy = feet[1] - me[1];
        float side = 0.0f, ahead = 0.0f;
        if (dy < arc.m_Low || dy > arc.m_High || !Local(me, left, forward, feet, side, ahead))
            return false;
        const float flat = std::sqrt(side * side + ahead * ahead);
        if (flat > reach + BodyRadius)
            return false;
        if (flat <= 0.4f)
            return true;
        constexpr float Deg = 57.29578f;
        const float at = std::atan2(side, ahead) * Deg, half = std::atan2(BodyRadius, flat) * Deg;
        for (const float a : { at, at - 360.0f, at + 360.0f })
            if (a >= arc.m_FromDeg - half && a <= arc.m_ToDeg + half)
                return true;
        return false;
    }

    /* Een beeld van het spel duurt nooit langer dan dit : daaronder loopt het spel langzamer dan de klok (gemeten 26-12-2026 :
       bij 14 beelden per seconde 0,69 keer zo snel). */
    constexpr std::uint64_t FrameMaxMs = 50;

    /* Vlakke snelheid (x, z) in m/s over minstens 120 ms : de poses van een ander komen in pakketjes. Een sprong telt niet.
       frameMax : voor onze eigen speler, elk beeld opgeroepen, FrameMaxMs. Dan telt de tijd van het spel, anders haalt een paard in
       volle galop op een trage pc de grens nooit. */
    struct Pace {
        float m_Pos[3] = {}, m_Vel[2] = {};
        std::uint64_t m_Ms = 0, m_FrameMs = 0, m_Played = 0;

        void Note(const float pos[3], std::uint64_t now, std::uint64_t frameMax = ~0ull) {
            m_Played += now - m_FrameMs < frameMax ? now - m_FrameMs : frameMax;
            m_FrameMs = now;
            const std::uint64_t dt = now - m_Ms;
            if (m_Ms != 0 && dt < 120)
                return;
            const float s = static_cast<float>(m_Played) / 1000.0f, x = pos[0] - m_Pos[0], z = pos[2] - m_Pos[2];
            const bool sane = m_Ms != 0 && dt < 600 && x * x + z * z < 60.0f * 60.0f * s * s;
            m_Vel[0] = sane ? x / s : 0.0f;
            m_Vel[1] = sane ? z / s : 0.0f;
            for (int i = 0; i < 3; i++)
                m_Pos[i] = pos[i];
            m_Ms = now;
            m_Played = 0;
        }
        float Speed() const { return std::sqrt(m_Vel[0] * m_Vel[0] + m_Vel[1] * m_Vel[1]); }
    };

    /* Hoe hard komen de twee naar elkaar toe (m/s) ? Min : ze gaan uit elkaar. */
    inline float Closing(const Pace& me, const Pace& other, const float from[3], const float to[3]) {
        const float dx = to[0] - from[0], dz = to[2] - from[2], len = std::sqrt(dx * dx + dz * dz);
        if (len < 0.05f)
            return 0.0f;
        return ((me.m_Vel[0] - other.m_Vel[0]) * dx + (me.m_Vel[1] - other.m_Vel[1]) * dz) / len;
    }

    /* Rijdt Link tegen hem aan ? length : van Link tot de neus van zijn paard of motor. */
    inline bool InFront(const float me[3], const float left[2], const float forward[2], const float feet[3], float length) {
        const float dy = feet[1] - me[1];
        float side = 0.0f, ahead = 0.0f;
        return dy > -2.6f && dy < 1.2f && Local(me, left, forward, feet, side, ahead) && std::fabs(side) <= BodyRadius + 0.35f && ahead > 0.0f
            && ahead <= length + BodyRadius;
    }

}
