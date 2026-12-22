// Alles wordt tijdens het compileren nagerekend : -fsyntax-only met de Switch-compiler is genoeg (C++17).
#include "../plugin/overlay/source/program/loot_rules.hpp"

#include <cstdio>
#include <initializer_list>

using namespace coop::loot_rules;

constexpr bool Check() {
    // Rood, blauw, zwart (aanname) : een keer buit.
    for (const char* n : { "Enemy_Bokoblin_Junior", "Enemy_Bokoblin_Middle", "Enemy_Bokoblin_Guard_Middle", "Enemy_Bokoblin_Senior",
             "Enemy_Moriblin_Junior", "Enemy_Lizalfos_Middle", "Enemy_Chuchu_Senior", "Enemy_Keese" })
        if (!(!BothGetLoot(n)))
            return false;
    // Zilver, goud (aanname), Lynels en zware bazen : allebei.
    for (const char* n : { "Enemy_Bokoblin_Dark", "Enemy_Moriblin_Dark", "Enemy_Lizalfos_Dark", "Enemy_Bokoblin_Gold", "Enemy_Lynel_Junior",
             "Enemy_Lynel_Senior", "Enemy_Giant_Middle", "Enemy_Golem_Fire", "Enemy_Sandworm" })
        if (!(BothGetLoot(n)))
            return false;
    // Losse delen, kleintjes, Stalnox, Fleaux en onbekende namen : oud gedrag.
    for (const char* n : { "Enemy_Golem_WeakPoint", "Enemy_Golem_Upper_Arm_L", "Enemy_Golem_Little_Fire", "Enemy_Giant_Bone",
             "Enemy_Giant_Greave_Iron_L", "Enemy_SiteBoss_Bow", "Enemy_Guardian_A", "Enemy_Onbekend", "" })
        if (!(!BothGetLoot(n)))
            return false;
    if (!(!BothGetLoot(nullptr)))
        return false;

    if (!(Judge(1, 0, true, false) == Verdict::Die))
        return false;
    if (!(Judge(2, FreshUs, true, false) == Verdict::Die))
        return false;
    if (!(Judge(0, 0, true, false) == Verdict::SavedState))
        return false;
    if (!(Judge(1, FreshUs + 1, true, false) == Verdict::Stale))
        return false;
    if (!(Judge(1, 0, false, false) == Verdict::NotSeenAlive))
        return false;
    if (!(Judge(1, 0, true, true) == Verdict::AlreadyLooted))
        return false;
    return true;
}

static_assert(Check());

int main() {
    std::puts("buitregels : OK");
    return 0;
}
