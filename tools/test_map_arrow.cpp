// Draaiing van de kaartpijl van de partner (map_arrow.hpp). Alles wordt tijdens het compileren nagerekend :
// -fsyntax-only met de Switch-compiler is genoeg (C++20).
#include "../plugin/overlay/source/program/map_arrow.hpp"

using namespace coop::map_arrow;

constexpr bool Near(float a, float b) { return a - b < 0.001f && b - a < 0.001f; }

// Punt van de pijl (0, 0.5) na het draaien, met de plaats van de stempel erbij ; op de kaart is x oost en y noord.
constexpr bool Points(float forwardX, float forwardZ, float x, float y) {
    float m[12] = { 32, 0, 0, 100, 0, 32, 0, 50, 0, 0, 0, 0 };
    Turn t;
    if (!FromForward(forwardX, forwardZ, t))
        return false;
    Rotate(m, t);
    return Near(m[1] * 0.5f, x * 16) && Near(m[5] * 0.5f, y * 16) && Near(m[3], 100) && Near(m[7], 50)
        && Near(m[0] * m[5] - m[1] * m[4], 32 * 32);   // niet gespiegeld, even groot
}

static_assert(Points(0, -1, 0, 1));    // noord : omhoog
static_assert(Points(1, 0, 1, 0));     // oost : rechts
static_assert(Points(0, 1, 0, -1));    // zuid : omlaag
static_assert(Points(-1, 0, -1, 0));   // west : links
static_assert(Points(0.3f, 0.4f, 0.6f, -0.8f));   // schuin omhoog kijken : alleen de richting telt

constexpr Turn Of(float x, float z) { Turn t; FromForward(x, z, t); return t; }

// Recht omhoog, of een onleesbare stand : geen nieuwe hoek.
constexpr bool Refused(float x, float z) { Turn t; return !FromForward(x, z, t) && t.m_Cos == 1.0f && t.m_Sin == 0.0f; }
static_assert(Refused(0, 0) && Refused(0.05f, 0.05f) && Refused(__builtin_nanf(""), 1));

// Rustig meedraaien : na een halve stap ertussenin, ook als hij zich omkeert ; na genoeg stappen aangekomen.
constexpr Turn Half = Toward(Of(0, -1), Of(1, 0), 0.5f);
static_assert(Near(Half.m_Cos, 0.70711f) && Near(Half.m_Sin, -0.70711f));
constexpr bool Arrives(Turn from, Turn to) {
    for (int i = 0; i < 60; i++) {
        from = Toward(from, to, 0.25f);
        if (!Near(from.m_Cos * from.m_Cos + from.m_Sin * from.m_Sin, 1))
            return false;
    }
    return Near(from.m_Cos, to.m_Cos) && Near(from.m_Sin, to.m_Sin);
}
static_assert(Arrives(Of(0, -1), Of(0, 1)) && Arrives(Of(1, 0), Of(-1, 0)) && Arrives(Of(0.1f, 1), Of(-0.1f, 1)));

// Minimap die meedraait met de camera : wie dezelfde kant op kijkt als de camera wijst omhoog, wie naar rechts kijkt naar rechts.
constexpr bool On(Turn world, Turn up, float x, float y) {
    const Turn t = OnScreen(world, up);
    return Near(-t.m_Sin, x) && Near(t.m_Cos, y);
}
static_assert(On(Of(1, 0), Of(1, 0), 0, 1) && On(Of(0, 1), Of(1, 0), 1, 0) && On(Of(0, -1), Of(1, 0), -1, 0) && On(Of(-1, 0), Of(1, 0), 0, -1));
static_assert(On(Of(1, 0), Of(0, 1), -1, 0) && On(Of(0, -1), Of(0, 1), 0, -1));
static_assert(On(Of(1, 0), Turn {}, 1, 0) && On(Of(0, 1), Turn {}, 0, -1));   // grote kaart : noord boven

// Punt aan de rand : schuift naar buiten, even groot en niet gedraaid.
constexpr bool Pushes(Turn outward, float dx, float dy) {
    float m[12] = { 32, 0, 0, 100, 0, 32, 0, 50, 0, 0, 0, 0 };
    Push(m, outward);
    return Near(m[3], 100 + dx * EdgePush) && Near(m[7], 50 + dy * EdgePush) && Near(m[0], 32) && Near(m[5], 32) && Near(m[1], 0) && Near(m[4], 0);
}
static_assert(Pushes(Of(1, 0), 1, 0) && Pushes(Of(0, -1), 0, 1) && Pushes(Of(-0.6f, 0.8f), -0.6f, -0.8f));
