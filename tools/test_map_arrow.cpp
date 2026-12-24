// Draaiing van de kaartpijl van de partner (map_arrow.hpp). Alles wordt tijdens het compileren nagerekend :
// -fsyntax-only met de Switch-compiler is genoeg (C++20).
#include "../plugin/overlay/source/program/map_arrow.hpp"

#include <initializer_list>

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

// Punt aan de rand : in elke zoomstand precies op de rand, in de goede richting, even groot en niet gedraaid.
constexpr float Radius = 79, Pane = 0.9f, Base = 2;
constexpr bool Between(float v, float lo, float hi) { return v > lo && v < hi; }
static_assert(Between(ViewMeters(Radius, Pane, 0.28f, Base), 156, 158));    // gewoon : gemeten ~158 m
static_assert(Between(ViewMeters(Radius, Pane, 0.1f, Base), 438, 440));     // ruim (motor, onbekend gebied)
static_assert(ViewMeters(Radius, Pane, 0, Base) == 0 && ViewMeters(0, Pane, 1, Base) == 0 && ViewMeters(Radius, Pane, __builtin_nanf(""), Base) == 0);

constexpr bool OnRim(float ex, float ey, float meters, float scale) {
    const float at = meters * scale * Base;    // zoals main+0xdc2a20 de plek van de stempel berekent
    float m[12] = { 32, 0, 0, 510 + ex * at * Pane, 0, 32, 0, -240 + ey * at * Pane, 0, 0, 0, 0 };
    ToRim(m, ex * at, ey * at, Pane, Radius);
    const float rim = Radius + RimOffset;
    return Between(m[3] - 510 - ex * rim, -0.01f, 0.01f) && Between(m[7] + 240 - ey * rim, -0.01f, 0.01f)
        && Near(m[0], 32) && Near(m[5], 32) && Near(m[1], 0) && Near(m[4], 0);
}
constexpr bool EveryZoom() {
    for (float scale : { 0.045f, 0.1f, 0.15f, 0.2f, 0.28f, 1.0f }) {
        const float at = ViewMeters(Radius, Pane, scale, Base) * DotStampAt;
        if (!OnRim(1, 0, at, scale) || !OnRim(0, -1, at, scale) || !OnRim(-0.6f, 0.8f, at, scale))
            return false;
    }
    return true;
}
static_assert(EveryZoom());

// Inzoomen (0xe84740 : elk beeld 15 % van het verschil in 1/zoom) : de stempel van een beeld eerder blijft binnen het zicht.
constexpr bool StaysVisible(float from, float to) {
    float inverse = 1 / from;
    for (int i = 0; i < 60; i++) {
        const float now = ViewMeters(Radius, Pane, 1 / inverse, Base), end = ViewMeters(Radius, Pane, to, Base);
        const float stamp = (end < now ? end : now) * DotStampAt;
        inverse += (1 / to - inverse) * 0.15f;
        if (!(stamp < ViewMeters(Radius, Pane, 1 / inverse, Base)))
            return false;
    }
    return true;
}
static_assert(StaysVisible(0.1f, 0.28f) && StaysVisible(0.28f, 0.1f) && StaysVisible(0.045f, 0.28f));
static_assert(DotStampAt < DotUntil && DotUntil < DotFrom && DotFrom < 1);
