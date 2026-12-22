#include "../plugin/overlay/source/program/quest_share_rules.hpp"

using coop::quest_share_rules::SharedReward;

static_assert(SharedReward("Item_Ore_A", 7, 0, 3));
static_assert(SharedReward("NormalArrow", 2, 0, 10));
static_assert(SharedReward("Weapon_Sword_044", 0, 1400, 1));
static_assert(!SharedReward("Weapon_Sword_070", 0, 1400, 1)); /* Meesterzwaard : ieder zijn eigen */
static_assert(!SharedReward("Armor_001_Head", 4, 0, 1));      /* ARMR */
static_assert(!SharedReward("Obj_Maracas", 9, 1, 1));         /* KITM */
static_assert(!SharedReward("Item_Cook_A_01", 8, 1, 1));      /* recept gaat niet mee */
static_assert(!SharedReward("Item_Ore_A", 7, 0, 0));
static_assert(!SharedReward("Item_Ore_A", 7, 0, 1000));
static_assert(!SharedReward("", 7, 0, 1));
