// Regels voor voorwerpen die een ander al had (objects_rules.hpp). Alles wordt tijdens het compileren nagerekend.
#include "../plugin/overlay/source/program/objects_rules.hpp"

using namespace coop::objects_rules;

static_assert(LookAgain("Item_Fruit_I") && LookAgain("Weapon_Sword_001") && LookAgain("PutRupee_Blue"));
static_assert(!LookAgain("Enemy_Bokoblin_Junior") && !LookAgain("TBox_Field_Iron") && !LookAgain("Obj_KorokPot_A_01") && !LookAgain("DgnObj_EntranceElevator_A_01"));

/* Op welk moment het ook begint : er komen nog twee rondes, en daarna is het klaar. */
constexpr bool TwoRounds() {
    for (std::uint64_t start = 0; start < RetryEveryFrames; start++) {
        int rounds = 0;
        for (std::uint64_t f = start + 1; f < LookUntil(start); f++)
            rounds += f % RetryEveryFrames == 0;
        if (rounds != 2)
            return false;
    }
    return true;
}
static_assert(TwoRounds());
