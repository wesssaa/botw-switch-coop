// Regels voor vijanden zonder kaartnummer (night_rules.hpp).
// Alles wordt tijdens het compileren nagerekend : -fsyntax-only met de Switch-compiler is genoeg (C++20).
#include "../plugin/overlay/source/program/aggro_rules.hpp"
#include "../plugin/overlay/source/program/loot_rules.hpp"
#include "../plugin/overlay/source/program/night_rules.hpp"

using namespace coop::night_rules;

constexpr const char* Stal = "Enemy_Bokoblin_Bone_Junior";
constexpr std::uint32_t Nr = MakeNumber(2, 7);

static_assert(Allowed(Stal) && IsBone(Stal));
static_assert(Allowed("Enemy_Assassin_Middle") && !IsBone("Enemy_Assassin_Middle"));
// Geen bazen, losse hoofden, geplaatste of vermomde soorten, en geen namen die er alleen op lijken.
static_assert(!Allowed(nullptr) && !Allowed("") && !Allowed("Enemy_") && !Allowed("Enemy_Ganon") && !Allowed("Weapon_Sword_001"));
static_assert(!Allowed("Enemy_Bokoblin_Bone_Junior_Head") && !Allowed("Enemy_Bokoblin_Bone_Junior_AllDay"));
static_assert(!Allowed("Enemy_Assassin_Junior_Npc_001") && !Allowed("Enemy_Assassin_Azito_Middle") && !Allowed("Enemy_Assassin_Boss"));

// Een keer buit en geen zware baas : "door de partner verslagen" haalt onze kopie weg (night_enemies.cpp, Finish).
constexpr bool Ordinary() {
    for (const char* n : Bones)
        if (coop::loot_rules::BothGetLoot(n) || coop::aggro_rules::IsHeavyBoss(n))
            return false;
    for (const char* n : Yiga)
        if (coop::loot_rules::BothGetLoot(n) || coop::aggro_rules::IsHeavyBoss(n))
            return false;
    return true;
}
static_assert(Ordinary());

// Nummer : speler en volgnummer, het volgnummer loopt nooit door in het spelernummer.
static_assert(Nr == 0x02000007u && OwnerOf(Nr) == 2);
static_assert(OwnerOf(MakeNumber(255, 0xffffffffu)) == 255);

// Berichten.
static_assert(ValidMessage(2, Nr, Stal, Alive, 1) && ValidMessage(2, Nr, Stal, Gone, 0));
static_assert(ValidMessage(1, Nr, Stal, Killed, 0), "verslaan mag ook de ander melden");
static_assert(!ValidMessage(1, Nr, Stal, Alive, 1) && !ValidMessage(1, Nr, Stal, Gone, 0), "alleen de eigenaar");
static_assert(!ValidMessage(0, 7, Stal, Alive, 1) && !ValidMessage(2, MakeNumber(2, 0), Stal, Alive, 1));
static_assert(!ValidMessage(256, Nr, Stal, Killed, 0));
static_assert(!ValidMessage(2, Nr, Stal, 3, 1) && !ValidMessage(2, Nr, Stal, Alive, -1) && !ValidMessage(2, Nr, Stal, Alive, MaxLife + 1));
static_assert(!ValidMessage(2, Nr, "Enemy_Ganon", Alive, 1));

// Dageraad : om 5 uur ruimt het spel zelf op, wij grijpen pas in vanaf 6 uur ; 's avonds vanaf 20 uur mag het weer.
static_assert(!BonesGone(0.0f) && !BonesGone(5.5f * 15) && BonesGone(6.0f * 15) && BonesGone(12.0f * 15));
static_assert(!BonesGone(21.0f * 15) && !BonesGone(359.9f));

// Van twee spelers koppelt er altijd precies een.
static_assert(WeWaitAndPair(2, 1) != WeWaitAndPair(1, 2) && WeWaitAndPair(2, 1));
// Het kleinste nummer wacht langer dan een meldronde, en de ander daarna nog minstens twee rondes langer.
static_assert(AnnounceWaitUs(1, 2) > AnnounceUs && AnnounceWaitUs(2, 1) >= AnnounceWaitUs(1, 2) + 2 * AnnounceUs);

// De eigenaar meldt vaak genoeg om niet als stil te gelden.
static_assert(SilenceUs > 3 * AnnounceUs && KeepRadius > CreateRadius);

int main() {
    return 0;
}
