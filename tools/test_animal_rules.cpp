// Test van animal_rules.hpp : bij het compileren al uitgevoerd (static_assert).
#include "../plugin/overlay/source/program/animal_rules.hpp"

using namespace coop::animal_rules;

static_assert(IsShared("Animal_WildGoat_A") && IsShared("Animal_Doe_A") && IsShared("Animal_Wolf_C") && IsShared("Animal_Bear_B")
    && IsShared("Animal_Boar_A") && IsShared("Animal_Sheep_A"));
static_assert(!IsShared("Animal_Horse_A") && !IsShared("Animal_Donkey_C") && !IsShared("Animal_Sunazarashi_A") && !IsShared("Animal_Dog_A")
    && !IsShared("Animal_Kokko_A") && !IsShared("Animal_RupeeRabbit_A") && !IsShared("Animal_Crow_A") && !IsShared("Animal_Fish_A")
    && !IsShared("Animal_Insect_F") && !IsShared("Enemy_Bokoblin_Junior") && !IsShared("") && !IsShared(nullptr));
static_assert(IsPet("Animal_Dog_A") && IsPet("Animal_Dog_C") && IsPet("Animal_Kokko_A"));
static_assert(!IsPet("Animal_Kokko_B") && !IsPet("Animal_Sheep_A") && !IsPet("") && !IsPet(nullptr)); // Kokko_B : opdracht
static_assert(!Release(30.0f, -1, 20) && !Release(30.0f, 20, 20)); // gewoon dier
static_assert(!Release(30.0f, 10, 20));                             // hersteld
static_assert(Release(30.0f, 20, 5) && Release(30.0f, 20, 0));      // geraakt, dood
static_assert(Release(30.0f, -1, 0) && Release(1.0f, 20, 20));      // al dood, of wij zitten erop

int main() { return 0; }
