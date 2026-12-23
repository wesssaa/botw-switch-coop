// Paard van de partner volgen (horse_follow.hpp).
// Alles wordt tijdens het compileren nagerekend : -fsyntax-only met de Switch-compiler is genoeg (C++20).
#include "../plugin/overlay/source/program/horse_follow.hpp"

using coop::horse_follow::Glide;
using coop::horse_follow::Watch;

constexpr void Spot(float (&m)[12], float x) {
    for (int i = 0; i < 12; i++)
        m[i] = i % 5 == 0 ? 1.0f : 0.0f;
    m[3] = x;
}

// 5 m/s, 5 plekken per seconde, 30 beelden per seconde : elk beeld een gelijke stap, nooit terug, snelheid klopt ongeveer.
constexpr bool Walks() {
    Glide g;
    float m[12] = {}, out[12] = {};
    Spot(m, 0.0f);
    g.Reset(m);
    float last = 0.0f;
    std::uint64_t next = 10000;
    for (std::uint64_t now = 10000; now < 14000; now += 33) {
        if (now >= next) {
            Spot(m, static_cast<float>(now - 10000) * 0.005f);
            g.Push(m, now);
            next += 200;
        }
        const float speed = g.At(now, out), step = out[3] - last;
        if (now > 11500 && (step < 0.10f || step > 0.23f || speed < 4.0f || speed > 6.0f))
            return false;
        last = out[3];
    }
    return last > 18.0f;
}
static_assert(Walks());

// Stil : precies de laatste plek, snelheid 0, ook na een herhaling van dezelfde plek.
constexpr bool Rests() {
    Glide g;
    float m[12] = {}, out[12] = {};
    Spot(m, 1.0f);
    g.Reset(m);
    if (g.At(5, out) != 0.0f || out[3] != 1.0f)
        return false;
    Spot(m, 2.0f);
    g.Push(m, 1000);
    if (!(g.At(1100, out) > 0.0f) || out[3] <= 1.0f || out[3] >= 2.0f)
        return false;
    if (g.At(1400, out) != 0.0f || out[3] != 2.0f)
        return false;
    g.Push(m, 2000);
    return g.At(2033, out) == 0.0f && out[3] == 2.0f;
}
static_assert(Rests());

// Gefloten : 111 m verder staat het er meteen, zonder dwars door het land te glijden en zonder galop.
constexpr bool Jumps() {
    Glide g;
    float m[12] = {}, out[12] = {};
    Spot(m, 0.0f);
    g.Reset(m);
    Spot(m, 111.0f);
    g.Push(m, 1000);
    return g.At(1000, out) == 0.0f && out[3] == 111.0f;
}
static_assert(Jumps());

constexpr int Kept(bool tacked, bool loaded, float distance) {
    Watch w;
    w.Seen();
    if (loaded)
        w.Loading();
    int n = 0;
    while (n < 1000 && w.Keep(tacked, distance * distance))
        n++;
    return n;
}
static_assert(Kept(true, false, 1400.0f) == 1000);              // ver weg : de laatste plek blijft
static_assert(Kept(true, true, 1400.0f) == 1000);               // ook na reizen
static_assert(Kept(true, false, 10.0f) == Watch::LostScans);    // stal
static_assert(Kept(true, true, 10.0f) == Watch::LoadScans);     // na het laden even wachten tot het er staat
static_assert(Kept(false, false, 1400.0f) == Watch::WildScans); // wild paard : weg is weg
static_assert(Kept(false, true, 10.0f) == Watch::WildScans);
