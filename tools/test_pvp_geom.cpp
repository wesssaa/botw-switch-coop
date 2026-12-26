// Essais de la geometrie des coups entre joueurs (plugin pvp_geom.hpp).
// zig c++ -std=c++23 -O1 tools/test_pvp_geom.cpp -o test && ./test ; zwaaien en aanrijden staan in test_pvp_swings.cpp
#include "../plugin/overlay/source/program/pvp_geom.hpp"

#include <cstdio>

using namespace coop::pvp::geom;

constexpr float Abs(float v) { return v < 0 ? -v : v; }
// Bij een fout : het regelnummer van de mislukte controle.
#define Check(what, ok) if (!(ok)) return __LINE__

static int Run() {
    // Pijl / voorwerp : traject tussen twee beelden.
    const float feet[3] = { 10, 0, 10 };
    const float a0[3] = { 0, 1.0f, 10 }, a1[3] = { 20, 1.0f, 10 };   // dwars door de borst
    const float b0[3] = { 0, 2.5f, 10 }, b1[3] = { 20, 2.5f, 10 };   // erboven langs
    const float c0[3] = { 0, 1.0f, 11 }, c1[3] = { 20, 1.0f, 11 };   // 1 m ernaast
    const float d0[3] = { 0, 1.0f, 10 }, d1[3] = { 5, 1.0f, 10 };    // stopt ervoor
    Check("pijl dwars door het lichaam", CrossesBody(a0, a1, feet, ArrowExtra));
    Check("pijl erboven langs", !CrossesBody(b0, b1, feet, ArrowExtra));
    Check("pijl 1 m ernaast", !CrossesBody(c0, c1, feet, ArrowExtra));
    Check("pijl die ervoor stopt", !CrossesBody(d0, d1, feet, ArrowExtra));
    const float e0[3] = { 0, 1.0f, 10.53f }, e1[3] = { 20, 1.0f, 10.53f };  // 0,53 m ernaast (test : zag eruit als mis)
    Check("pijl 0,53 m ernaast is mis", !CrossesBody(e0, e1, feet, ArrowExtra));
    const float g0[3] = { 0, 1.0f, 10.3f }, g1[3] = { 20, 1.0f, 10.3f };
    Check("pijl 0,3 m van het midden raakt", CrossesBody(g0, g1, feet, ArrowExtra));
    const float r0[3] = { 10.2f, 6.0f, 10 }, r1[3] = { 10.2f, 1.4f, 10 };  // steen valt op het hoofd
    Check("steen valt van boven op de partner", CrossesBody(r0, r1, feet, 0.5f));
    const float s0[3] = { 10.6f, 1.0f, 10 };
    Check("stilstaand punt in het lichaam", CrossesBody(s0, s0, feet, 0.5f));
    const float s1[3] = { 12.0f, 1.0f, 10 };
    Check("stilstaand punt 2 m ernaast", !CrossesBody(s1, s1, feet, 0.5f));
    Check("afstand tussen evenwijdige lijnstukken", Abs(SegmentDistance(a0, a1, c0, c1) - 1.0f) < 1e-4f);
    return 0;
}

int main() {
    const int line = Run();  // 0, of de regel van de fout
    std::printf("%s %d\n", line == 0 ? "OK pvp_geom" : "FOUT op regel", line);
    return line != 0;
}
