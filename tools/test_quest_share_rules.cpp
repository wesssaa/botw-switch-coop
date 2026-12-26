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

/* Laat binnengekomen bij een lang spel : 300 beloningen achter elkaar, ook met gaten, en er valt niets weg. */
using namespace coop::quest_share_rules;
static_assert(AwaitingSlots >= 627 && EarlySlots >= 300 && MaxOwed >= WaitingMax);

constexpr int Kept(int slots, int rewards) {
    int list[1024] = {};
    int next = 5;
    list[7] = -1; /* al bezet : blijft staan */
    for (int n = 1; n <= rewards; n++) {
        const int slot = SlotFor(next, slots, [&](int i) { return list[i] == 0; });
        list[slot] = n;
        next = (slot + 1) % slots;
    }
    int kept = 0;
    for (int i = 0; i < slots; i++)
        kept += list[i] > 0;
    return list[7] == -1 || rewards >= slots ? kept : -1;
}
static_assert(Kept(EarlySlots, 300) == 300 && Kept(EarlySlots, EarlySlots - 1) == EarlySlots - 1);
static_assert(Kept(128, 300) == 128); /* vol : de oudste gaat weg, nooit buiten de lijst */

constexpr bool Owed() {
    std::uint64_t keys[3] = {};
    int count = 0;
    return AddOwed(keys, count, 3, 1) && AddOwed(keys, count, 3, 1) && count == 1 && AddOwed(keys, count, 3, 2) && AddOwed(keys, count, 3, 3)
        && !AddOwed(keys, count, 3, 4) && AddOwed(keys, count, 3, 2) && count == 3;
}
static_assert(Owed());
