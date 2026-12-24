// Alles wordt tijdens het compileren nagerekend : -fsyntax-only met de Switch-compiler is genoeg (C++17).
#include "../plugin/overlay/source/program/flame_rules.hpp"

#include <initializer_list>

using namespace coop::flame_rules;

// Rechtop (as van het wapen omhoog), op (x, 1, z).
constexpr Shape Up(const char* name, float x, float z) {
    const float m[12] = { 1, 0, 0, x, 0, 0, 1, 1, 0, -1, 0, z };
    return Place(ShapeOf(name), m);
}

constexpr bool Near(float a, float b) { return a - b < 1e-3f && b - a < 1e-3f; }

constexpr bool Check() {
    const Shape torch = Up("CoopWeapon_Weapon_Sword_043", 0, 0);
    if (!Near(torch.m_A[1], 1.8f) || !Near(torch.m_A[0], 0) || !Near(torch.m_A[2], 0))
        return false;
    // Fakkel aan fakkel : 0,3 + 0,3 + 0,3 m.
    if (!Touches(torch, Up("Weapon_Sword_043", 0.89f, 0)) || Touches(torch, Up("Weapon_Sword_043", 0.91f, 0)))
        return false;
    // Knuppel naast de fakkel, speer die er met zijn steel langs komt (de punt telt), tweehandig wapen.
    if (!Touches(torch, Up("Weapon_Sword_004", 0, 0.8f)) || Touches(torch, Up("Weapon_Spear_004", 0.8f, 0)) || !Touches(torch, Up("Weapon_Lsword_004", 0.8f, 0)))
        return false;
    // Schild : alleen echt aanraken (zijn hart ligt op 0,145 m naast en hier op z + 0,1).
    if (!Touches(torch, Place(ShapeOf("Weapon_Shield_001"), std::initializer_list<float>({ 1, 0, 0, 0.3f, 0, 1, 0, 1.9f, 0, 0, 1, 0 }).begin()))
        || Touches(torch, Place(ShapeOf("Weapon_Shield_001"), std::initializer_list<float>({ 1, 0, 0, 0.6f, 0, 1, 0, 1.9f, 0, 0, 1, 0 }).begin())))
        return false;
    // Pijl op de boog wel, boog, schede, koker en Slate niet.
    if (ShapeOf("NormalArrow").m_Radius <= 0)
        return false;
    for (const char* n : { "Weapon_Bow_001", "Weapon_Sheath_001", "Weapon_Lsheath_001", "Weapon_Quiver_001", "Item_Conductor", "FireArrow", "" })
        if (ShapeOf(n).m_Radius != 0)
            return false;
    if (ShapeOf(nullptr).m_Radius != 0 || Touches(torch, {}) || Touches({}, torch))
        return false;
    // Kruisende en evenwijdige lijnstukken.
    Shape p, q;
    p.m_A[0] = -1, p.m_B[0] = 1, q.m_A[1] = q.m_B[1] = 2, q.m_A[2] = -1, q.m_B[2] = 1;
    if (!Near(Dist2(p, q), 4))
        return false;
    q = p;
    q.m_A[1] = q.m_B[1] = 3;
    return Near(Dist2(p, q), 9);
}
static_assert(Check());

// Fakkelkop op een hoogte : brandend hoog, uit laag.
constexpr Shape Head(const char* name, float x, float y) {
    const float m[12] = { 1, 0, 0, x, 0, 0, 1, y - 0.8f, 0, -1, 0, 0 };
    return Place(ShapeOf(name), m);
}
constexpr const char* Torch = "Weapon_Sword_043";
constexpr Shape Lit = Head("CoopWeapon_Weapon_Sword_043", 0, 2.1f);
static_assert(IsTorch(Torch) && IsTorch("CoopWeapon_Weapon_Sword_043") && !IsTorch("Weapon_Sword_044") && !IsTorch("Weapon_Lsword_004")
    && !IsTorch("Weapon_Shield_001") && !IsTorch("NormalArrow") && !IsTorch(nullptr));
// Naast elkaar : hoog tegen laag telt niet als raken, wel als vlakbij. Verder dan 1 m of te veel hoogteverschil niet.
static_assert(!Touches(Lit, Head(Torch, 0.9f, 0.5f)) && TorchNear(Lit, Head(Torch, 0.9f, 0.5f)) && TorchNear(Head(Torch, 0.9f, 0.5f), Lit));
static_assert(!TorchNear(Lit, Head(Torch, 1.1f, 0.5f)) && !TorchNear(Lit, Head(Torch, 0, -0.3f)) && !TorchNear(Lit, {}) && !TorchNear({}, Lit));
// Zwaai : 0,4 m in twee beelden wel, een zwaaiende arm bij het lopen niet, een gat in de metingen niet.
constexpr float From[3] = { 0, 0.5f, 0 }, Fast[3] = { 0.4f, 0.5f, 0 }, Slow[3] = { 0.2f, 0.5f, 0 };
static_assert(Swings(From, Fast, 2) && !Swings(From, Slow, 2) && !Swings(From, Fast, 0) && !Swings(From, Fast, 30));
// De zwaai gaat tussen twee metingen langs de vlam : begin en eind liggen erbuiten, de weg niet.
constexpr Shape Left = Head(Torch, -1.2f, 1.5f), Right = Head(Torch, 1.2f, 1.5f);
static_assert(!TorchNear(Lit, Left) && !TorchNear(Lit, Right) && TorchNear(Lit, Path(Left, Right)));

int main() { return 0; }

/* Warmte van de vlam van de partner. */
static_assert(coop::flame_rules::WarmedBy(-5.0f, 0.5f) == 20.0f);  /* kou in de bergen, vlakbij : warm genoeg */
static_assert(coop::flame_rules::WarmedBy(-5.0f, 3.0f) == -5.0f);  /* te ver */
static_assert(coop::flame_rules::WarmedBy(-20.0f, 2.9f) > -20.0f && coop::flame_rules::WarmedBy(-20.0f, 2.9f) < 0.0f);
static_assert(coop::flame_rules::WarmedBy(45.0f, 0.0f) == 45.0f && coop::flame_rules::WarmedBy(25.0f, 0.0f) == 25.0f); /* nooit te heet */
