// Regels voor kleding en sleutelvoorwerpen voor allebei (item_share_rules.hpp).
// Alles wordt tijdens het compileren nagerekend : -fsyntax-only met de Switch-compiler is genoeg (C++20).
#include "../plugin/overlay/source/program/item_share_rules.hpp"

using namespace coop::item_share_rules;

static_assert(IsArmor("Armor_043_Lower") && !IsArmor("Weapon_Sword_044") && !IsArmor(nullptr));
// Gewone inhoud van een kist gaat nooit naar de ander.
static_assert(!SharedKeyItem("Weapon_Sword_044") && !SharedKeyItem("Item_Ore_A") && !SharedKeyItem("NormalArrow") && !SharedKeyItem("PutRupee"));
static_assert(!SharedKeyItem("Obj_DungeonClearSeal") && !SharedKeyItem("Obj_KorokNuts") && !SharedKeyItem("Obj_HeroSoul_Rito"));
static_assert(!SharedKeyItem("PlayerStole2") && !SharedKeyItem("Obj_DRStone_Get") && !SharedKeyItem("Obj_KeySmall") && !SharedKeyItem(nullptr));
static_assert(!SharedKeyItem("Obj_Magnetglove") && !SharedKeyItem("Obj_Camera") && !SharedKeyItem("Obj_FireArrow_A_01"));
static_assert(!SharedKeyItem("Obj_Armor_115_Head") && IsArmor("Armor_115_Head"));
static_assert(SharedKeyItem("Obj_Maracas"));

constexpr std::uint64_t S = 1000000;
static_assert(FromChest(100 * S, 98 * S) && FromChest(100 * S, 103 * S) && FromChest(100 * S, 70 * S));
static_assert(!FromChest(100 * S, 0) && !FromChest(100 * S, 69 * S) && !FromChest(100 * S, 106 * S), "een dubbele aankoop blijft");
static_assert(FromChest(2 * S, 1 * S), "ook vlak na het starten");
