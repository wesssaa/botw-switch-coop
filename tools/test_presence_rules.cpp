// Regels voor kaartvijanden die maar bij een speler bestaan (presence_rules.hpp).
// Alles wordt tijdens het compileren nagerekend : -fsyntax-only met de Switch-compiler is genoeg (C++20).
#include "../plugin/overlay/source/program/loot_rules.hpp"
#include "../plugin/overlay/source/program/presence_rules.hpp"

using namespace coop::presence_rules;

// Gewone vijanden krijgen een kopie, ook met een andere rang of een andere soort.
static_assert(Copyable("Enemy_Bokoblin_Junior") && Copyable("Enemy_Bokoblin_Guard_Junior") && Copyable("Enemy_Moriblin_Senior_Volcano"));
static_assert(Copyable("Enemy_Chuchu_Junior") && Copyable("Enemy_Keese") && Copyable("Enemy_Keese_Fire") && Copyable("Enemy_Octarock"));
// Geen bazen, Guardians, skeletten, losse hoofden, opdrachtvijanden, Yiga of andere acteurs.
static_assert(!Copyable(nullptr) && !Copyable("") && !Copyable("Enemy_") && !Copyable("Enemy_Ganon") && !Copyable("Enemy_Lynel_Dark"));
static_assert(!Copyable("Enemy_Guardian_A_Fixed_Moss") && !Copyable("Enemy_Giant_Junior") && !Copyable("Enemy_Golem_Junior"));
static_assert(!Copyable("Enemy_Bokoblin_Bone_Junior") && !Copyable("Enemy_Bokoblin_Bone_Junior_Head") && !Copyable("Enemy_Assassin_Junior"));
static_assert(!Copyable("Weapon_Sword_001") && !Copyable("Enemy_Bokoblin_Quest"));

// Zilver en goud van een gewone soort mogen wel een kopie krijgen : enemy_life regelt daar de buit.
static_assert(Copyable("Enemy_Bokoblin_Dark") && coop::loot_rules::BothGetLoot("Enemy_Bokoblin_Dark"));

// Leven 0 is niet altijd dood.
static_assert(DeathCounts("Enemy_Bokoblin_Junior") && DeathCounts("Enemy_Guardian_A") && DeathCounts("Enemy_Lynel_Dark"));
static_assert(!DeathCounts("Enemy_Bokoblin_Bone_Junior") && !DeathCounts("Enemy_Giant_Bone_AllDay") && !DeathCounts("Enemy_GanonBeast"));
static_assert(!DeathCounts("Enemy_SiteBoss_Bow") && !DeathCounts("Enemy_Assassin_Boss"));

// De vlag is er meestal eerder (gemeten : tot 3,9 s, een Guardian tot 6,5 s).
static_assert(DeathWaitUs("Enemy_Bokoblin_Junior", false) > 3900000 && DeathWaitUs("Enemy_Guardian_A", false) > 6500000);
static_assert(DeathWaitUs("Enemy_Guardian_A", true) == 1000000);

static_assert(ValidMessage(1, 0x2f4244e6, "Enemy_Chuchu_Junior", 3, 3));
static_assert(!ValidMessage(0, 1, "Enemy_Keese", 1, 1) && !ValidMessage(1, 0, "Enemy_Keese", 1, 1) && !ValidMessage(1, 1, "Npc_Keese", 1, 1));
static_assert(!ValidMessage(1, 1, "Enemy_Keese", 0, 1) && !ValidMessage(1, 1, "Enemy_Keese", 2, 1) && !ValidMessage(1, 1, "Enemy_Keese", 1, 1000001));

static_assert(CreateRadius < KeepRadius && KeepRadius < ReportRadius && WaitUs > AnnounceUs && SilenceUs > 2 * AnnounceUs);

// Draken vliegen hun eigen route ; alleen Naydra met de vloek is een gevecht.
static_assert(IsDragon("Enemy_Dragon_Fire") && IsDragon("Enemy_Dragon_Electric_Far") && IsDragon("Enemy_Dragon_Grudge") && !IsDragon(nullptr));
static_assert(IsSkyDragon("Enemy_Dragon_Ice_Far") && !IsSkyDragon("Enemy_Dragon_Grudge") && !IsSkyDragon("Enemy_Dragon_Grudge_Far"));
static_assert(!IsDragon("Enemy_Lizalfos_Junior") && !IsDragon("Enemy_Bokoblin_Junior") && !Copyable("Enemy_Dragon_Fire"));
