// Vloeiend volgen van een vastgehouden voorwerp (rune_stream.hpp).
// Alles wordt tijdens het compileren nagerekend : -fsyntax-only met de Switch-compiler is genoeg (C++20).
#include "../plugin/overlay/source/program/rune_stream.hpp"

using coop::rune_stream::Stream;

constexpr void Spot(float (&m)[12], float x) {
    for (int i = 0; i < 12; i++)
        m[i] = i % 5 == 0 ? 1.0f : 0.0f;
    m[3] = x;
}
constexpr float Abs(float v) { return v < 0 ? -v : v; }

// 2 m/s, 30 standen per seconde, reistijd 20..60 ms door elkaar : nooit terug, nooit een sprong, snelheid klopt.
constexpr bool Smooth(std::uint32_t clock) {
    Stream s;
    float m[12] = {}, out[12] = {}, v[3] = {};
    const int travel[4] = { 20, 45, 30, 60 };
    int sent = 0;
    float last = -1.0f;
    for (std::uint64_t now = 100000; now < 104000; now += 33) {
        while (sent * 33 + travel[sent % 4] + 100000 <= static_cast<int>(now)) {
            Spot(m, sent * 0.066f);
            s.Push(clock + static_cast<std::uint32_t>(sent * 33), m, 100000 + sent * 33 + travel[sent % 4]);
            sent++;
        }
        if (!s.At(now, out, v))
            continue;
        if (now > 101500) {
            const float step = out[3] - last;
            if (step < 0.04f || step > 0.09f || Abs(v[0] - 2.0f) > 0.05f)
                return false;
        }
        last = out[3];
    }
    return last > 7.4f && s.DelayMs() <= coop::rune_stream::MaxDelayMs;
}
static_assert(Smooth(5000));
static_assert(Smooth(0xffffff00u)); // de klok van de zender loopt rond

// Stil, dan weer bewegen : geen kruipende aanloop van 250 ms, en aan het eind precies de laatste stand zonder snelheid.
constexpr bool Rest() {
    Stream s;
    float m[12] = {}, out[12] = {}, v[3] = {};
    Spot(m, 1.0f);
    s.Push(1000, m, 9000);
    Spot(m, 2.0f);
    s.Push(1250, m, 9250);
    if (!s.At(9250, out, v) || out[3] != 1.0f)
        return false;
    for (int i = 0; i < 20; i++)
        s.At(9600, out, v);
    return out[3] == 2.0f && v[0] == 0.0f;
}
static_assert(Rest());

// Oude of dubbele stand telt niet ; zonder standen niets.
constexpr bool Old() {
    Stream s;
    float m[12] = {}, out[12] = {}, v[3] = {};
    if (s.At(1, out, v))
        return false;
    Spot(m, 1.0f);
    s.Push(1000, m, 9000);
    Spot(m, 5.0f);
    s.Push(1000, m, 9010);
    s.Push(900, m, 9020);
    return s.At(9500, out, v) && out[3] == 1.0f;
}
static_assert(Old());

// Kwart slag : halverwege nog steeds haaks en niet gekrompen.
constexpr bool Turn() {
    const float a[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
    const float b[12] = { 0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0 };
    float o[12] = {};
    coop::rune_stream::Mix(a, b, 0.5f, o);
    const float length = o[0] * o[0] + o[4] * o[4] + o[8] * o[8];
    const float dot = o[0] * o[2] + o[4] * o[6] + o[8] * o[10];
    return Abs(length - 1.0f) < 0.001f && Abs(dot) < 0.001f && Abs(o[0] - 0.7071f) < 0.001f && Abs(o[2] - 0.7071f) < 0.001f;
}
static_assert(Turn());
