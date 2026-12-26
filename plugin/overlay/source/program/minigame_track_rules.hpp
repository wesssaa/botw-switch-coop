#pragma once

#include "minigame_rules.hpp"

/*
 * De baan duidelijk maken : palen langs de kant en waar de volgende poort is. Zonder spel te testen (tools/test_minigame_track.cpp) en
 * alleen uit de baanbeschrijving, dus een baan verplaatsen is alleen de tabel in minigame_courses.hpp wijzigen.
 */
namespace coop::minigame_track_rules {

    using namespace coop::minigame_rules;

    inline float Length(const Course& c) {
        float sum = 0.0f;
        for (int i = 0; i < c.m_Count; i++)
            sum += Flat(Before(c, i), c.m_Gates[i].m_Pos);
        return sum;
    }

    /* Punt op de lijn start, poort 1, poort 2 ... op zoveel meter ; geeft de poort waar het heen gaat. */
    inline int OnLine(const Course& c, float at, float out[3]) {
        int leg = 0;
        for (float n; leg + 1 < c.m_Count && at > (n = Flat(Before(c, leg), c.m_Gates[leg].m_Pos)); leg++)
            at -= n;
        const float* a = Before(c, leg);
        const float* b = c.m_Gates[leg].m_Pos;
        const float n = Flat(a, b), t = n < 0.01f || at > n ? 1.0f : at < 0.0f ? 0.0f : at / n;
        for (int i = 0; i < 3; i++)
            out[i] = a[i] + (b[i] - a[i]) * t;
        return leg;
    }

    /* Hoever Link op die lijn is ; next : zijn volgende poort. */
    inline float Along(const Course& c, int next, const float p[3]) {
        float sum = 0.0f;
        for (int i = 0; i < next && i < c.m_Count; i++)
            sum += Flat(Before(c, i), c.m_Gates[i].m_Pos);
        if (next >= c.m_Count)
            return sum;
        const float* a = Before(c, next);
        const float* b = c.m_Gates[next].m_Pos;
        const float n = Flat(a, b);
        const float t = n < 0.01f ? 0.0f : ((p[0] - a[0]) * (b[0] - a[0]) + (p[2] - a[2]) * (b[2] - a[2])) / n;
        return sum + (t < 0.0f ? 0.0f : t > n ? n : t);
    }

    inline int Posts(const Course& c) {
        const Edge& e = c.m_Edge;
        if (e.m_Half <= 0.0f || c.m_Count <= 0)
            return 0;
        return e.m_Posts != nullptr ? e.m_Count : 2 * static_cast<int>(Length(c) / e.m_Step + 0.5f);
    }

    /* Paal i. false : hier geen (tabel : hoogte 0). */
    inline bool PostAt(const Course& c, int i, float out[3], float& yaw) {
        const Edge& e = c.m_Edge;
        float p[3], q[3];
        const float at = (static_cast<float>(i / 2) + 0.5f) * e.m_Step;
        OnLine(c, at - 6.0f, q);
        OnLine(c, at + 6.0f, p);   /* over een knik heen : dan staat de paal schuin ertussenin */
        yaw = Flat(q, p) < 0.01f ? c.m_Yaw : std::atan2(p[0] - q[0], p[2] - q[2]);
        if (e.m_Posts != nullptr) {
            std::memcpy(out, e.m_Posts[i].m_Pos, 12);
            return out[1] != 0.0f;
        }
        OnLine(c, at, out);
        /* Wie langs yaw kijkt, heeft (cos, -sin) aan zijn linkerhand. */
        const float side = i % 2 == 0 ? e.m_Half : -e.m_Half;
        out[0] += std::cos(yaw) * side;
        out[1] += e.m_Up;
        out[2] -= std::sin(yaw) * side;
        return true;
    }

    /* Palen die er nu horen te staan : vlak achter Link tot een eind voor hem. Hoogstens `slots`, op volgorde. */
    inline void Window(const Course& c, float along, int slots, int& first, int& end) {
        constexpr float BehindM = 14.0f;
        const int all = Posts(c);
        int row = all == 0 ? 0 : static_cast<int>((along - BehindM) / c.m_Edge.m_Step);
        row = row < 0 ? 0 : row;
        first = 2 * row < all ? 2 * row : all;
        end = first + slots < all ? first + slots : all;
    }

    /* Waar de poort is, gezien vanaf de camera (forward over de grond, lengte 1). */
    enum class Side : std::uint8_t { Ahead, Left, Right, Behind };
    inline Side SideOf(float fx, float fz, float dx, float dz) {
        const float n = std::hypot(dx, dz);
        if (n < 1.0f)
            return Side::Ahead;
        const float ahead = (fx * dx + fz * dz) / n, right = (fx * dz - fz * dx) / n;
        return ahead > 0.90f ? Side::Ahead : ahead < -0.77f ? Side::Behind : right > 0.0f ? Side::Right : Side::Left;
    }

    /* "<<  Poort 3 van 9   85 m". Ver weg per 5 meter : dan verandert de tekst niet elk beeld. */
    inline void GuideText(const Course& c, int next, float meters, Side side, bool english, char* out, std::size_t cap) {
        out[0] = '\0';
        if (next < 0 || next >= c.m_Count)
            return;
        const int m = meters > 20.0f ? 5 * static_cast<int>(meters / 5.0f + 0.5f) : static_cast<int>(meters + 0.5f);
        char gate[32];
        if (next == c.m_Count - 1)
            std::snprintf(gate, sizeof(gate), "Finish");
        else
            std::snprintf(gate, sizeof(gate), english ? "Gate %d of %d" : "Poort %d van %d", next + 1, c.m_Count);
        std::snprintf(out, cap, "%s%s   %d m%s", side == Side::Left ? "<<  " : "", gate, m,
            side == Side::Right ? "  >>" : side != Side::Behind ? "" : english ? "  (behind you)" : "  (achter je)");
    }

}
