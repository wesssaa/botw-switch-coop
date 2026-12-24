// Merk op de kaartspelden van de partner (pin_rules.hpp) ; -fsyntax-only is genoeg (C++20).
#include "../plugin/overlay/source/program/pin_rules.hpp"

using namespace coop::pin_rules;

constexpr bool Close(float v) { const float d = Mark(v) - v; return d < 0.07f && d > -0.07f; }
static_assert(Close(0) && Close(-1427.5f) && Close(337.62f) && Close(4999.99f) && Close(-5000) && Close(0.01f));

constexpr bool Marked(float x, float y, float z) { const float p[3] = { Mark(x), Mark(y), Mark(z) }; return IsMarked(p); }
static_assert(Marked(0, 0, 0) && Marked(-1427.5f, 337.62f, 1988.4f));

constexpr float Own[3] = { -1427.5f, 337.62f, 1988.4f }, Zero[3] = { 0, 0, 0 };
static_assert(!IsMarked(Own) && !IsMarked(Zero));
constexpr float Half[3] = { Mark(1), Mark(2), 3 };   // alle drie moeten het merk hebben
static_assert(!IsMarked(Half));

// Nummer van de eigenaar in het merk van de hoogte.
constexpr int OwnerOf(int number) { const float p[3] = { Mark(-1427.5f), Mark(337.62f, number), Mark(1988.4f) }; return Owner(p); }
static_assert(OwnerOf(0) == 0 && OwnerOf(1) == 1 && OwnerOf(4) == 4 && OwnerOf(5) == 0 && OwnerOf(-1) == 0 && Owner(Own) == -1);
constexpr float Close4 = Mark(337.62f, 4) - 337.62f;
static_assert(Close4 < 0.07f && Close4 > -0.07f);
