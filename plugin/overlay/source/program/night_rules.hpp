#pragma once

#include <cstdint>
#include <initializer_list>
#include <string_view>

/*
 * Vijanden zonder kaartnummer (HashId 0) : zuivere regels, zonder het spel. Nagerekend door tools/test_night_rules.cpp.
 * Alle afstanden en tijden zijn keuzes, geen metingen.
 */
namespace coop::night_rules {

    inline constexpr float         PairRadius = 30.0f;     /* zelfde naam zo dichtbij = dezelfde vijand */
    inline constexpr std::uint64_t PairWindowUs = 5000000; /* zo lang mag een eigen vijand nog koppelen */
    inline constexpr std::uint64_t CreateWaitUs = 1500000; /* zo lang zoeken voor er een kopie komt ; daarna kan koppelen nog */
    inline constexpr std::uint64_t SilenceUs = 5000000;    /* zo lang niets gehoord = opruimen (de eigenaar meldt 1x per s) */
    inline constexpr std::uint64_t AnnounceUs = 1000000;
    inline constexpr int           MaxCopies = 8;         /* gewone kopieen ; is het vol, dan zie WhoYields */
    inline constexpr int           MaxUrgent = 14;        /* zoveel als er alleen nog vijanden dichtbij of in gevecht staan */
    inline constexpr float         UrgentRadius = 25.0f;  /* zo dicht bij een van beide spelers telt een vijand altijd */
    inline constexpr float         YieldMargin = 20.0f;   /* zoveel dichterbij voor een ander wijkt : anders wisselt het steeds */
    inline constexpr std::uint64_t FightUs = 10000000;    /* zo lang na het laatste gevecht telt hij nog als vechtend */
    inline constexpr float         CreateRadius = 80.0f;   /* kopie maken als ze zo dicht bij onze speler hoort */
    inline constexpr float         KeepRadius = 130.0f;    /* verder weg : kopie weg, later eventueel opnieuw */
    inline constexpr int           MaxLife = 1000000;

    /* Exacte namen uit ActorInfo.product.sbyml (1.9.0). Niet : *_AllDay (geplaatst), *_Head (los hoofd), *_Azito_*
       (schuilplaats), *_Quest, bazen. Junior_Npc_* : Yiga die zich als reiziger voordeed, nadat hij zich liet zien. */
    inline constexpr const char* Bones[] = {
        "Enemy_Bokoblin_Bone_Junior", "Enemy_Moriblin_Bone_Junior", "Enemy_Lizalfos_Bone_Junior",
    };
    inline constexpr const char* Yiga[] = {
        "Enemy_Assassin_Junior", "Enemy_Assassin_Middle", "Enemy_Assassin_Senior", "Enemy_Assassin_Shooter_Junior",
        "Enemy_Assassin_Junior_Npc_001", "Enemy_Assassin_Junior_Npc_002",
    };
    /* De andere soorten die het spel zelf ergens neerzet (AutoPlacement*_Enemy_*.bfevfl), ook overdag. Bewust niet :
       Enemy_Keese_Swarm en Enemy_Bee_Swarm. Een zwerm is een acteur voor tientallen beesten, zoekt altijd de speler van zijn
       eigen spel op en valt bij de eerste klap uiteen in losse vleermuizen met leven 0. De Stalnox (Enemy_Giant_Bone) staat
       op de kaart : die gaat via zijn kaartnummer. */
    inline constexpr const char* Wild[] = {
        "Enemy_Chuchu_Junior", "Enemy_Chuchu_Middle", "Enemy_Chuchu_Senior",
        "Enemy_Chuchu_Fire_Junior", "Enemy_Chuchu_Fire_Middle", "Enemy_Chuchu_Fire_Senior",
        "Enemy_Chuchu_Ice_Junior", "Enemy_Chuchu_Ice_Middle", "Enemy_Chuchu_Ice_Senior",
        "Enemy_Chuchu_Electric_Junior", "Enemy_Chuchu_Electric_Middle", "Enemy_Chuchu_Electric_Senior",
        "Enemy_Keese", "Enemy_Keese_Fire", "Enemy_Keese_Ice", "Enemy_Keese_Electric",
        "Enemy_Lizalfos_Junior", "Enemy_Lizalfos_Middle", "Enemy_Lizalfos_Senior",
        "Enemy_Lizalfos_Fire", "Enemy_Lizalfos_Ice", "Enemy_Lizalfos_Electric",
        "Enemy_Octarock", "Enemy_Octarock_Forest", "Enemy_Octarock_Desert", "Enemy_Octarock_Snow",
        "Enemy_Wizzrobe_Fire", "Enemy_Wizzrobe_Ice", "Enemy_Wizzrobe_Electric",
        "Enemy_Wizzrobe_Fire_Senior", "Enemy_Wizzrobe_Ice_Senior", "Enemy_Wizzrobe_Electric_Senior",
        "Enemy_Golem_Little", "Enemy_Golem_Little_Fire", "Enemy_Golem_Little_Ice",
    };

    constexpr bool IsBone(const char* name) {
        if (name != nullptr)
            for (const char* n : Bones)
                if (std::string_view(name) == n)
                    return true;
        return false;
    }

    constexpr bool Allowed(const char* name) {
        if (name != nullptr)
            for (const char* n : Yiga)
                if (std::string_view(name) == n)
                    return true;
        if (name != nullptr)
            for (const char* n : Wild)
                if (std::string_view(name) == n)
                    return true;
        return IsBone(name);
    }

    /* Wapen dat het spel zelf aan een Yiga geeft (main+0xbe3d50 ; de geplaatste Yiga op de kaart hebben dezelfde). Alleen voor
       een kopie waarvan de partner geen wapens meldde : zonder komt hij met lege handen. nullptr : niets invullen. */
    constexpr const char* DefaultWeapon(const char* name) {
        if (name == nullptr)
            return nullptr;
        const std::string_view n(name);
        return n == "Enemy_Assassin_Middle" ? "Weapon_Lsword_074" : n == "Enemy_Assassin_Shooter_Junior" ? "Weapon_Bow_040"
            : n.starts_with("Enemy_Assassin_Junior") ? "Weapon_Sword_053" : nullptr;
    }

    /* Overdag horen er geen skeletten te staan. Ruim binnen de dag : het spel ruimt zijn eigen skeletten zelf op.
       time : TimeMgr::mTime, 0..360, 15 per uur. */
    constexpr bool BonesGone(float time) { return time >= 6.0f * 15.0f && time < 20.0f * 15.0f; }

    /* De eigenaar valt weg terwijl zijn kopie hier leeft : mag onze speler hem houden ? Alleen van dichtbij, en een skelet niet
       meer vlak voor de dageraad : dan ruimt het spel van de eigenaar hem juist op. */
    constexpr bool MayAdopt(const char* name, int life, float distance, float time) {
        return life > 0 && distance < CreateRadius && (!IsBone(name) || time >= 20.0f * 15.0f || time < 4.5f * 15.0f);
    }

    /* De eigenaar meldt "weg" : is hij er zelf vandaan (reizen, laden), dan laadde zijn spel hem uit en mag onze kopie blijven.
       Staat hij er vlakbij, dan verdween de vijand echt (Yiga in rook) en gaat de kopie ook weg. */
    constexpr bool OwnerLeftIt(float ownerDistance) { return ownerDistance >= CreateRadius; }

    /* Wapens (bericht EARM) : alleen echte wapennamen, want een onbekende naam komt zo in het spel. "None" = niet opgegeven. */
    constexpr bool ValidWeapon(std::string_view name) {
        if (name == "None")
            return true;
        for (const std::string_view kind : { "Weapon_Sword_", "Weapon_Lsword_", "Weapon_Spear_", "Weapon_Bow_", "Weapon_Shield_" }) {
            if (!name.starts_with(kind) || name.size() != kind.size() + 3)
                continue;
            for (const char c : name.substr(kind.size()))
                if (c < '0' || c > '9')
                    return false;
            return true;
        }
        return false;
    }
    constexpr bool ValidArrow(std::string_view name) {
        for (const std::string_view arrow : { "None", "NormalArrow", "FireArrow", "IceArrow", "ElectricArrow", "BombArrow_A", "AncientArrow" })
            if (name == arrow)
                return true;
        return false;
    }

    /* Zelfde wapens ? De pijl telt niet mee. */
    template <int N, int L>
    constexpr bool SameWeapons(const char (&a)[N][L], const char (&b)[N][L], int weapons) {
        for (int i = 0; i < weapons; i++)
            if (std::string_view(a[i]) != std::string_view(b[i]))
                return false;
        return true;
    }

    /* ---- Volle lijst ---- */

    /* Klein spul wijkt eerder. */
    constexpr bool IsSmall(const char* name) {
        const std::string_view n(name);
        return n.starts_with("Enemy_Keese") || (n.starts_with("Enemy_Chuchu_") && n.ends_with("Junior"));
    }

    /* Hoe zwaar telt een vijand ? 3 dringend, 2 dringend maar klein, 1 gewoon, 0 klein. nearest : afstand tot de dichtstbijzijnde
       van beide spelers. */
    struct Weight {
        int   m_Tier = 0;
        float m_Nearest = 0.0f;
    };
    constexpr Weight Weigh(const char* name, bool fighting, float nearest) {
        return { (fighting || nearest < UrgentRadius ? 2 : 0) + (IsSmall(name) ? 0 : 1), nearest };
    }
    constexpr bool IsUrgent(const Weight& w) { return w.m_Tier >= 2; }

    struct Slot {
        bool   m_Copy = false;  /* door ons gemaakt en nog hier ; onwaar = vrij, weggaand of een echte vijand van ons spel */
        bool   m_Fixed = false; /* in aanmaak of stervend : niet weghalen */
        Weight m_Weight;
    };
    inline constexpr int Room = -1, NoRoom = -2;

    /* Plek voor een nieuwe kopie : Room, NoRoom, of het nummer van de kopie die eerst weg moet. Wijken doet alleen een kopie die niet
       dringend is : nooit een echte vijand van ons spel, en nooit iets dat vecht of vlak bij een speler staat. */
    template <int N>
    constexpr int WhoYields(const Slot (&slots)[N], const Weight& fresh) {
        int copies = 0, weakest = -1;
        for (int i = 0; i < N; i++) {
            const Slot& s = slots[i];
            if (!s.m_Copy)
                continue;
            copies++;
            if (s.m_Fixed || IsUrgent(s.m_Weight))
                continue;
            if (weakest < 0 || s.m_Weight.m_Tier < slots[weakest].m_Weight.m_Tier
                || (s.m_Weight.m_Tier == slots[weakest].m_Weight.m_Tier && s.m_Weight.m_Nearest > slots[weakest].m_Weight.m_Nearest))
                weakest = i;
        }
        if (copies < MaxCopies)
            return Room;
        if (weakest >= 0) {
            const Weight& w = slots[weakest].m_Weight;
            if (fresh.m_Tier > w.m_Tier || (fresh.m_Tier == w.m_Tier && fresh.m_Nearest + YieldMargin < w.m_Nearest))
                return weakest;
        }
        return IsUrgent(fresh) && copies < MaxUrgent ? Room : NoRoom;
    }

    /* Kunstnummer : speler in wiens wereld de vijand opdook (8 bits) en volgnummer (24 bits, nooit 0). */
    constexpr std::uint32_t MakeNumber(int player, std::uint32_t serial) {
        return static_cast<std::uint32_t>(player) << 24 | (serial & 0xffffffu);
    }
    constexpr int OwnerOf(std::uint32_t number) { return static_cast<int>(number >> 24); }

    enum State : unsigned { Gone = 0, Alive = 1, Killed = 2 };

    /* Mag `from` dit melden ? Alleen de eigenaar zegt dat hij er is of weg is ; verslaan kan allebei. */
    constexpr bool ValidMessage(int from, std::uint32_t number, const char* name, unsigned state, int life) {
        return from > 0 && from <= 255 && OwnerOf(number) != 0 && (number & 0xffffffu) != 0 && Allowed(name) && state <= Killed
            && life >= 0 && life <= MaxLife && (state == Killed || OwnerOf(number) == from);
    }

    /* Bij twee eigen vijanden van dezelfde soort telt die van het kleinste spelernummer. Het grootste nummer wacht
       met melden en kopieren, zodat het eerst kan koppelen. */
    constexpr bool WeWaitAndPair(int localId, int partnerId) { return localId > partnerId; }

    /* Wachten met melden van een eigen vijand. Ook het kleinste nummer wacht even : langer dan de meldtijd, zodat het na
       een onderbreking eerst opnieuw kan koppelen, maar duidelijk korter dan de ander. */
    constexpr std::uint64_t AnnounceWaitUs(int localId, int partnerId) {
        return WeWaitAndPair(localId, partnerId) ? PairWindowUs : 2 * AnnounceUs;
    }

}
