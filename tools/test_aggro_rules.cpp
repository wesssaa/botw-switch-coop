// Test van aggro_rules.hpp : bij het compileren al uitgevoerd (static_assert).
#include "../plugin/overlay/source/program/aggro_rules.hpp"

using coop::aggro_rules::IsHeavyBoss;

static_assert(IsHeavyBoss("Enemy_Lynel_Junior") && IsHeavyBoss("Enemy_Giant_Middle") && IsHeavyBoss("Enemy_Giant_Bone")
    && IsHeavyBoss("Enemy_Golem_Fire_R") && IsHeavyBoss("Enemy_Sandworm") && IsHeavyBoss("Enemy_SandwormR"));
static_assert(!IsHeavyBoss("Enemy_Golem_Little") && !IsHeavyBoss("Enemy_Golem_Little_Ice") && !IsHeavyBoss("Enemy_Bokoblin_Dark")
    && !IsHeavyBoss("Enemy_Guardian_A") && !IsHeavyBoss("") && !IsHeavyBoss(nullptr));

int main() { return 0; }
