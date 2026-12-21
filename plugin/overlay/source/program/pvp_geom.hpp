#pragma once

#include <cmath>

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

    /* Portee d'une arme d'apres son genre ('p' lance, 'l' grande epee, sinon epee). */
    constexpr float Reach(char kind) { return kind == 'p' ? 3.6f : kind == 'l' ? 3.1f : 2.7f; } /* +0,4..0,5 m na speltest 20-12-2026 : alleen heel dichtbij raakte */

    /*
     * Le coup touche-t-il ? player = position de Link, forward = (x, z) de l'axe avant de Link (non normalise), feet =
     * pieds du partenaire. Dans la portee (plus le rayon du corps), a hauteur (-1,6 m a +1,8 m) et devant Link dans un
     * cone de +-70 degres, sauf attaque tournoyante (spin : tout autour).
     */
    constexpr bool InSwing(const float player[3], const float forward[2], const float feet[3], float reach, bool spin) {
        const float dx = feet[0] - player[0], dy = feet[1] - player[1], dz = feet[2] - player[2];
        const float flat = std::sqrt(dx * dx + dz * dz);
        if (flat > reach + BodyRadius || dy < -1.6f || dy > 1.8f)
            return false;
        if (spin || flat <= 0.4f)
            return true;
        const float fl = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1]);
        if (fl < 1e-3f)
            return false;
        return (forward[0] * dx + forward[1] * dz) / (fl * flat) >= 0.34f; /* cos 70 degres */
    }

}
