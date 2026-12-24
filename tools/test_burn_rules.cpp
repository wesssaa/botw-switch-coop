/* Brand delen (burn_rules.hpp). Alles wordt tijdens het compileren nagerekend : -fsyntax-only -std=gnu++23. */
#include "../plugin/overlay/source/program/burn_rules.hpp"

using namespace coop::burning;

static_assert(ShouldSend(1, 0, 100, 0));    /* vat vlam */
static_assert(!ShouldSend(1, 1, 159, 100)); /* nog geen herhaling */
static_assert(ShouldSend(1, 1, 160, 100));
static_assert(ShouldSend(2, 1, 101, 100));  /* wordt blauw */
static_assert(ShouldSend(0, 1, 101, 100));  /* dooft */
static_assert(!ShouldSend(0, 0, 9999, 0));
static_assert(StaleFrames > 2 * RepeatFrames); /* een gemiste herhaling dooft niets */

constexpr const char* Yes[] = { "Enemy_Bokoblin_Junior", "Obj_TreeConiferous_A_01", "SignalFireWood", "KibakoDungeon",
    "Kibako_Contain_01", "BarrelBomb", "Barrel", "Obj_Plant_IvyBurn_01", "FldObj_SignboardWood_A_01", "Obj_ShieldFenceWood_A_01" };
/* Fakkels en vuren hebben hun eigen regels ; Link, Koroks en gewone spullen nooit. */
constexpr const char* No[] = { "FireWood", "FireWoodFromBundle", "SwitchCandlestick", "FldObj_TorchStand_A_01", "GameROMPlayer",
    "Weapon_Sword_019", "Obj_TreeKorok_A_01", "Item_Fruit_A", "NPC_Shop01", "Obj_Plant_Weed_A_01" };

constexpr bool Names() {
    for (const char* n : Yes)
        if (!IsShared(n))
            return false;
    for (const char* n : No)
        if (IsShared(n))
            return false;
    return true;
}
static_assert(Names());
