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
// Geen bazen, losse hoofden, geplaatste soorten of reizigers, en geen namen die er alleen op lijken.
static_assert(!Allowed(nullptr) && !Allowed("") && !Allowed("Enemy_") && !Allowed("Enemy_Ganon") && !Allowed("Weapon_Sword_001"));
static_assert(!Allowed("Enemy_Bokoblin_Bone_Junior_Head") && !Allowed("Enemy_Bokoblin_Bone_Junior_AllDay"));
static_assert(Allowed("Enemy_Assassin_Junior_Npc_001") && !IsBone("Enemy_Assassin_Junior_Npc_002"), "vermomde Yiga die zich liet zien");
static_assert(!Allowed("Npc_Assassin_001") && !Allowed("Enemy_Assassin_Azito_Middle") && !Allowed("Enemy_Assassin_Boss"));

// Een keer buit en geen zware baas : "door de partner verslagen" haalt onze kopie weg (night_enemies.cpp, Finish).
constexpr bool Ordinary() {
    for (const char* n : Bones)
        if (coop::loot_rules::BothGetLoot(n) || coop::aggro_rules::IsHeavyBoss(n))
            return false;
    for (const char* n : Wild)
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

// Eigenaar valt weg : een levende kopie vlakbij blijft, een skelet niet meer rond de dageraad of overdag.
static_assert(MayAdopt(Stal, 5, 10.0f, 23.0f * 15) && MayAdopt(Stal, 5, 10.0f, 2.0f * 15) && MayAdopt("Enemy_Assassin_Junior", 5, 10.0f, 12.0f * 15));
static_assert(!MayAdopt(Stal, 5, 10.0f, 5.0f * 15) && !MayAdopt(Stal, 5, 10.0f, 12.0f * 15));
static_assert(!MayAdopt(Stal, 0, 10.0f, 23.0f * 15) && !MayAdopt(Stal, -1, 10.0f, 23.0f * 15) && !MayAdopt(Stal, 5, CreateRadius, 23.0f * 15));

// "Weg" terwijl de eigenaar ernaast staat : echt verdwenen, onze kopie blijft dan niet staan.
static_assert(!OwnerLeftIt(5.0f) && !OwnerLeftIt(79.0f) && OwnerLeftIt(CreateRadius) && OwnerLeftIt(400.0f));

// Los spul dat het spel zelf neerzet : wel gedeeld ; zwermen, Stalnox, zilveren en gouden soorten niet.
static_assert(Allowed("Enemy_Moriblin_Bone_Junior") && Allowed("Enemy_Lizalfos_Bone_Junior"));
static_assert(Allowed("Enemy_Chuchu_Junior") && Allowed("Enemy_Wizzrobe_Ice_Senior") && Allowed("Enemy_Keese") && !IsBone("Enemy_Keese"));
static_assert(!Allowed("Enemy_Keese_Swarm") && !Allowed("Enemy_Bee_Swarm") && !Allowed("Enemy_Giant_Bone") && !Allowed("Enemy_Keese_AllDay"));
static_assert(!Allowed("Enemy_Lizalfos_Dark") && !Allowed("Enemy_Lizalfos_Gold") && !Allowed("Enemy_Lizalfos_Guard_Junior"));

// Yiga zonder gemelde wapens : wat het spel hem zelf geeft. Een skelet mag wel met lege handen komen.
static_assert(ValidWeapon(DefaultWeapon("Enemy_Assassin_Middle")) && ValidWeapon(DefaultWeapon("Enemy_Assassin_Shooter_Junior")));
static_assert(ValidWeapon(DefaultWeapon("Enemy_Assassin_Junior")) && ValidWeapon(DefaultWeapon("Enemy_Assassin_Junior_Npc_002")));
static_assert(DefaultWeapon(Stal) == nullptr && DefaultWeapon("Enemy_Assassin_Senior") == nullptr && DefaultWeapon(nullptr) == nullptr);

// Wapens : alleen namen die het spel kent.
static_assert(ValidWeapon("None") && ValidWeapon("Weapon_Sword_044") && ValidWeapon("Weapon_Lsword_013") && ValidWeapon("Weapon_Spear_034"));
static_assert(ValidWeapon("Weapon_Bow_040") && ValidWeapon("Weapon_Shield_035"));
static_assert(!ValidWeapon("") && !ValidWeapon("Weapon_Sword_") && !ValidWeapon("Weapon_Sword_04") && !ValidWeapon("Weapon_Sword_0444"));
static_assert(!ValidWeapon("Weapon_Sword_04x") && !ValidWeapon("Weapon_Sheath_044") && !ValidWeapon("Enemy_Ganon") && !ValidWeapon("%s%n"));
static_assert(ValidArrow("None") && ValidArrow("BombArrow_A") && !ValidArrow("") && !ValidArrow("BrightArrow") && !ValidArrow("Weapon_Bow_040"));

using Gear = char[3][24]; // twee wapens en de pijl
constexpr Gear Bare = { "None", "None", "NormalArrow" }, Club = { "Weapon_Sword_044", "None", "NormalArrow" };
constexpr Gear ClubFire = { "Weapon_Sword_044", "None", "FireArrow" }, Bow = { "Weapon_Bow_040", "None", "NormalArrow" };
static_assert(SameWeapons(Club, Club, 2) && SameWeapons(Club, ClubFire, 2) && !SameWeapons(Club, Bow, 2));
static_assert(SameWeapons(Bare, Bare, 2) && !SameWeapons(Club, Bare, 2), "met lege handen is ook een verschil");

// Een kopie komt na minstens een meldronde zoeken, en ruim binnen de tijd waarin een eigen vijand nog kan koppelen.
static_assert(CreateWaitUs > AnnounceUs && CreateWaitUs + 2 * AnnounceUs < PairWindowUs);

// ---- Volle lijst ----
constexpr const char* Chuchu = "Enemy_Chuchu_Junior";
constexpr const char* Wizz = "Enemy_Wizzrobe_Fire";
static_assert(IsSmall("Enemy_Keese_Fire") && IsSmall(Chuchu) && !IsSmall("Enemy_Chuchu_Senior") && !IsSmall(Stal) && !IsSmall("Enemy_Lizalfos_Junior"));
static_assert(IsUrgent(Weigh(Chuchu, false, 5.0f)) && IsUrgent(Weigh(Wizz, true, 100.0f)) && !IsUrgent(Weigh(Wizz, false, 60.0f)));

struct List {
    Slot m_Slots[20] = {};
    int  m_Count = 0;
    constexpr List& Add(int n, const Weight& w, bool copy = true, bool fixed = false) {
        while (n-- > 0)
            m_Slots[m_Count++] = { copy, fixed, w };
        return *this;
    }
    constexpr int For(const Weight& fresh) const { return WhoYields(m_Slots, fresh); }
};
constexpr List Full() { return List {}.Add(7, Weigh(Stal, false, 40.0f)).Add(1, Weigh(Stal, false, 90.0f)); }
constexpr List Fights() { return List {}.Add(8, Weigh(Stal, true, 60.0f)); }

static_assert(List {}.For(Weigh(Chuchu, false, 79.0f)) == Room && List {}.Add(7, Weigh(Stal, false, 40.0f)).For(Weigh(Stal, false, 70.0f)) == Room);
static_assert(Full().For(Weigh(Wizz, false, 30.0f)) == 7, "de verste wijkt");
static_assert(Full().For(Weigh(Wizz, false, 80.0f)) == NoRoom, "maar niet voor iets dat bijna even ver is");
static_assert(Full().For(Weigh(Chuchu, false, 30.0f)) == NoRoom, "klein spul verdringt geen gewone vijand");
static_assert(List {}.Add(4, Weigh(Stal, false, 90.0f)).Add(4, Weigh(Chuchu, false, 30.0f)).For(Weigh(Wizz, false, 79.0f)) == 4, "klein spul wijkt het eerst");
static_assert(Full().For(Weigh(Chuchu, false, 10.0f)) == 7 && Full().For(Weigh(Chuchu, true, 70.0f)) == 7, "dichtbij of in gevecht : altijd plek");
// Alles vecht al : dan komt er een bij, en niemand verdwijnt uit een gevecht.
static_assert(Fights().For(Weigh(Wizz, true, 60.0f)) == Room && Fights().For(Weigh(Wizz, false, 30.0f)) == NoRoom);
static_assert(Fights().Add(MaxUrgent - 8, Weigh(Stal, true, 5.0f)).For(Weigh(Wizz, true, 5.0f)) == NoRoom);
// Echte vijanden van ons spel tellen niet mee en wijken nooit ; in aanmaak of stervend wijkt ook niet.
static_assert(List {}.Add(12, Weigh(Chuchu, false, 120.0f), false).For(Weigh(Wizz, true, 5.0f)) == Room);
static_assert(List {}.Add(5, Weigh(Chuchu, false, 129.0f), false).Add(8, Weigh(Stal, false, 60.0f)).For(Weigh(Wizz, true, 5.0f)) == 5);
static_assert(List {}.Add(8, Weigh(Stal, false, 90.0f), true, true).For(Weigh(Wizz, false, 5.0f)) == Room);
static_assert(List {}.Add(8, Weigh(Stal, false, 90.0f), true, true).For(Weigh(Wizz, false, 40.0f)) == NoRoom);
// Wie net week, verdringt de ander niet meteen weer.
static_assert(List {}.Add(8, Weigh(Stal, false, 60.0f)).For(Weigh(Stal, false, 90.0f)) == NoRoom);

using coop::aggro_rules::IsFightSequence;
static_assert(IsFightSequence("BattleWait") && IsFightSequence("AttackWait") && IsFightSequence("Notice") && IsFightSequence("Find") && IsFightSequence("ArrowShoot"));
static_assert(!IsFightSequence("SearchWait") && !IsFightSequence("Sleep") && !IsFightSequence("Wait") && !IsFightSequence("None") && !IsFightSequence("") && !IsFightSequence(nullptr));

// Van twee spelers koppelt er altijd precies een.
static_assert(WeWaitAndPair(2, 1) != WeWaitAndPair(1, 2) && WeWaitAndPair(2, 1));
// Het kleinste nummer wacht langer dan een meldronde, en de ander daarna nog minstens twee rondes langer.
static_assert(AnnounceWaitUs(1, 2) > AnnounceUs && AnnounceWaitUs(2, 1) >= AnnounceWaitUs(1, 2) + 2 * AnnounceUs);

// De eigenaar meldt vaak genoeg om niet als stil te gelden.
static_assert(SilenceUs > 3 * AnnounceUs && KeepRadius > CreateRadius);

int main() {
    return 0;
}
