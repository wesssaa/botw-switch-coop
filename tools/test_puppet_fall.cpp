/* aarch64-none-elf-g++ -std=gnu++23 -Wall -Werror -fsyntax-only -Iplugin/overlay/source/program tools/test_puppet_fall.cpp */
#include "puppet_fall.hpp"
using namespace coop::puppet_fall;
constexpr bool Near(float a, float b, float m = 0.02f) { return a - b < m && b - a < m; }
/* Waar de heup in de wereld komt : uit de clip, gekanteld en geschoven. */
constexpr Hip World(Hip clip, Lean l) { const Hip h = Turned(clip, l.m_Degrees); return { h.m_Up + l.m_Up, h.m_Along + l.m_Along }; }
constexpr bool FallsWell(int d) {
    float before = 2.0f;
    for (int ms = 0; ms <= 700; ms += 33) { /* alleen omlaag, nooit door de grond */
        const Hip h = World(Standing, Falling(ms, d));
        if (h.m_Up > before + 0.001f || h.m_Up < Lying[d].m_Up - 0.01f)
            return false;
        before = h.m_Up;
    }
    for (int ms = 0; ms <= 200; ms += 33) { /* overvloeien : de heup blijft liggen, het lichaam ook (kanteling + clip = 90) */
        const Lean l = Settling(ms, d);
        const float t = Clamp01(static_cast<float>(ms) / MorphMs);
        const Hip h = World(Mix(Standing, Lying[d], t), l);
        if (!Near(h.m_Up, Lying[d].m_Up) || !Near(h.m_Along, Lying[d].m_Along) || !Near(l.m_Degrees + 90.0f * t, 90.0f))
            return false;
    }
    const Lean start = Falling(0, d), end = Settling(200, d), land = Falling(DelayMs + FallMs, d), down = Settling(0, d);
    return Near(start.m_Degrees, 0) && Near(start.m_Up, 0) && Near(start.m_Along, 0) && Near(end.m_Degrees, 0) && Near(end.m_Up, 0) && Near(end.m_Along, 0)
        && Near(land.m_Degrees, down.m_Degrees) && Near(land.m_Up, down.m_Up) && Near(land.m_Along, down.m_Along);
}
static_assert(FallsWell(0) && FallsWell(1) && FallsWell(2) && FallsWell(3));
/* Dood : blijft liggen zolang hij 0 levens meldt, en niet voor altijd. */
static_assert(StaysDead(0, 8000) && StaysDead(0, 59999) && !StaysDead(0, 60000) && !StaysDead(12, 8000) && !StaysDead(-1, 8000));
/* Uit de dood : begint precies zoals hij lag (alleen gekanteld), eindigt recht op zijn plek. */
static_assert(Near(Reviving(0, 112.0f).m_Degrees, 112.0f) && Near(Reviving(0, 112.0f).m_Up, 0) && Near(Reviving(0, 112.0f).m_Along, 0));
static_assert(Near(Reviving(200, 112.0f).m_Degrees, 0) && Near(Reviving(900, 112.0f).m_Up, 0) && Near(Reviving(900, 112.0f).m_Along, 0));
/* Hoofd (boven, kolom 1) : klap van voor naar achteren (-z), achter +z, links naar rechts (-x), rechts +x. */
constexpr float Head(int d, int row) {
    float m[12] = { 1, 0, 0, 5, 0, 1, 0, 6, 0, 0, 1, 7 };
    Apply(m, { 90.0f, 0.0f, 0.0f }, d);
    return m[row * 4 + 1];
}
static_assert(Near(Head(0, 2), -1) && Near(Head(1, 2), 1) && Near(Head(2, 0), -1) && Near(Head(3, 0), 1) && Near(Head(0, 1), 0));
