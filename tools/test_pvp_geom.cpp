// Essais de la geometrie des coups entre joueurs (plugin pvp_geom.hpp).
// Berekend door de compiler (static_assert), zoals de andere essais : aarch64-none-elf-g++ -std=gnu++20 -fsyntax-only
#include "../plugin/overlay/source/program/pvp_geom.hpp"

using namespace coop::pvp::geom;

constexpr float Abs(float v) { return v < 0 ? -v : v; }
// Bij een fout meldt de compiler het regelnummer van de mislukte controle (« reduces to (N == 0) »).
#define Check(what, ok) if (!(ok)) return __LINE__

consteval int Run() {
    const float link[3] = { 0, 0, 0 };
    const float north[2] = { 0, 1 };  // Link kijkt naar +z
    const float front[3] = { 0, 0, 2.0f }, behind[3] = { 0, 0, -2.0f }, side[3] = { 2.0f, 0, 0.2f }, far[3] = { 0, 0, 3.6f };
    Check("zwaard raakt partner 2 m voor Link", InSwing(link, north, front, Reach('s'), false));
    Check("zwaard raakt niet achter Link", !InSwing(link, north, behind, Reach('s'), false));
    Check("zwaard raakt niet opzij (84 graden)", !InSwing(link, north, side, Reach('s'), false));
    Check("ronddraaiende aanval raakt ook achter Link", InSwing(link, north, behind, Reach('s'), true));
    Check("zwaard haalt 3,6 m niet", !InSwing(link, north, far, Reach('s'), false));
    Check("speer haalt 3,6 m wel", InSwing(link, north, far, Reach('p'), false));
    const float above[3] = { 0, 2.5f, 1.0f }, step[3] = { 0, 1.0f, 1.0f };
    Check("niet als de partner 2,5 m hoger staat", !InSwing(link, north, above, Reach('l'), false));
    Check("wel op een trede van 1 m", InSwing(link, north, step, Reach('l'), false));
    const float zero[2] = { 0, 0 };
    Check("onbekende kijkrichting : geen treffer op afstand", !InSwing(link, zero, front, Reach('s'), false));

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

static_assert(Run() == 0, "pvp_geom");

int main() { return 0; }
