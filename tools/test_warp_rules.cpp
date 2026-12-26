/* Regels van de teleport, zonder spel : g++ -std=c++20 -fsyntax-only -I plugin/overlay/source/program tools/test_warp_rules.cpp */
#include "warp_rules.hpp"
using namespace coop;
using namespace coop::warp_rules;

static_assert(Solid(anim_state::Ground) && Solid(anim_state::Bike) && Solid(anim_state::SwimWait) && Solid(anim_state::Surf));
static_assert(!Solid(anim_state::Glide) && !Solid(anim_state::Fall) && !Solid(anim_state::Climb) && !Solid(anim_state::SurfAir));

static_assert(Choose(600, 0, 0.0f, true, anim_state::Fall) == Landing::Ground);
static_assert(Choose(100, 0, 0.0f, true, anim_state::Fall) == Landing::Wait);             /* net geland */
static_assert(Choose(0, 300, 1.0f, true, anim_state::Fall) == Landing::Wait);             /* sprongetje */
static_assert(Choose(0, 900, 12.0f, true, anim_state::Fall) == Landing::LastGround);      /* klimt net */
static_assert(Choose(0, 5000, 300.0f, true, anim_state::Fall) == Landing::Air);           /* zweeft al ver */
static_assert(Choose(0, 5000, -1.0f, true, anim_state::Fall) == Landing::Air);
static_assert(Choose(0, 5000, 120.0f, false, anim_state::Fall) == Landing::LastGround);   /* nog geen zweefdoek */
static_assert(Choose(0, 5000, 300.0f, false, anim_state::Fall) == Landing::Wait);
static_assert(Choose(0, 5000, -1.0f, false, anim_state::Fall) == Landing::Wait);

/* Klimmen en zweven : zelfde houding als hij, ook vlak boven de grond. */
static_assert(Choose(0, 900, 3.0f, true, anim_state::Climb) == Landing::Wall);
static_assert(Choose(0, 5000, -1.0f, false, anim_state::ClimbWait) == Landing::Wall);
static_assert(Choose(0, 900, 12.0f, true, anim_state::Glide) == Landing::Air);
static_assert(Choose(0, 900, 12.0f, false, anim_state::Glide) == Landing::LastGround);
static_assert(Choose(0, 300, 12.0f, true, anim_state::Glide) == Landing::Wait);
static_assert(Aloft(Landing::Air) && Aloft(Landing::Wall) && !Aloft(Landing::LastGround));
/* Camera naar het noorden (-z) : noord is stick omhoog, oost is stick naar rechts. */
static_assert(Toward(0, -1, 0, -1).m_Y == StickFull && Toward(0, -1, 0, -1).m_X == 0);
static_assert(Toward(1, 0, 0, -1).m_X == StickFull && Toward(1, 0, 0, -1).m_Y == 0);
static_assert(Toward(1, 0, 1, 0).m_Y == StickFull && Toward(0, 1, 1, 0).m_X == StickFull);

static_assert(Tap(4, 2, 0) == 4 && Tap(4, 2, 2) == 4 && Tap(4, 2, 3) == 0 && Tap(4, 2, 5) == 0 && Tap(4, 2, 6) == 4);
static_assert(Tap(4, 2, 60) == 4 && Tap(4, 2, 66) == 2 && Tap(4, 2, 72) == 4);

/* Kruimelspoor : alleen plekken waar de partner zelf was. */
constexpr bool TrailWalk() {
    Trail t;
    const float none[3] = { 0, 0, 0 };
    if (t.Find(none, Trail::Solid, 0, 1000) != nullptr)
        return false;
    for (int i = 0; i <= 100; i++) {        /* 10 m naar +x, elke 100 ms 10 cm */
        const float p[3] = { 0.1f * i, 5.0f, 0.0f };
        t.Add(p, Trail::Solid, 1000 + 100 * i);
    }
    const float at[3] = { 10.0f, 5.0f, 0.0f };
    const float* f = t.Find(at, Trail::Solid, 11000, 60000);
    return f != nullptr && f[0] <= 9.1f && f[0] >= 8.4f && f[1] == 5.0f && f[2] == 0.0f
        && t.Find(at, Trail::Wall, 11000, 60000) == nullptr && t.Find(at, Trail::Open, 11000, 60000) == f
        && t.Find(at, Trail::Solid, 20000, 3000) == nullptr;    /* te oud (bewegende vloer) */
}
constexpr bool TrailBreaks() {
    Trail t;
    const float a[3] = { 0, 0, 0 }, b[3] = { 2, 0, 0 }, far[3] = { 50, 0, 0 }, up[3] = { 50, 2, 0 };
    t.Add(a, Trail::Solid, 1); t.Add(b, Trail::Solid, 2);
    if (t.Find(b, Trail::Solid, 3, 1000) == nullptr)
        return false;
    t.Add(far, Trail::Solid, 3);    /* teleport : het oude spoor telt niet meer */
    if (t.Find(far, Trail::Open, 4, 1000) != nullptr)
        return false;
    t.Add(up, Trail::Wall, 4);
    return t.Find(up, Trail::Solid, 5, 1000) == nullptr        /* 2 m lager : andere verdieping */
        && t.Find(far, Trail::Wall, 5, 1000) != nullptr;
}
static_assert(TrailWalk() && TrailBreaks());
int main() { }
