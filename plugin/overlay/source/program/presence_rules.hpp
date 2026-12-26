#pragma once

#include <cstdint>
#include <string_view>

/*
 * Kaartvijanden die maar bij een van beide spelers bestaan : zuivere regels, zonder het spel. Nagerekend door
 * tools/test_presence_rules.cpp. Alle afstanden en tijden zijn keuzes ; alleen de vlagtijden zijn gemeten.
 */
namespace coop::presence_rules {

    inline constexpr float         ReportRadius = 150.0f;   /* zoals PosRadius in enemy_life.cpp */
    inline constexpr std::uint64_t FreshUs = 3000000;       /* zoals PosLifetimeUs in enemy_life.cpp */
    inline constexpr std::uint64_t AnnounceUs = 2000000;    /* zo vaak melden zolang de partner hem niet heeft */
    inline constexpr std::uint64_t WaitUs = 3000000;        /* zo lang krijgt ons eigen spel om hem zelf te laden */
    inline constexpr std::uint64_t LoadWaitUs = 10000000;   /* na een laadscherm langer */
    inline constexpr std::uint64_t SilenceUs = 6000000;     /* partner meldt hem niet meer : kopie weg ... */
    inline constexpr std::uint64_t FightUs = 60000000;      /* ... of pas dan, als hij vlak bij ons is */
    inline constexpr float         FightRadius = 40.0f;
    inline constexpr float         CreateRadius = 60.0f;
    inline constexpr float         KeepRadius = 110.0f;
    inline constexpr int           MaxCopies = 4;
    inline constexpr int           MaxVanished = 3;

    constexpr bool Has(const char* name, const char* part) {
        return std::string_view(name).find(part) != std::string_view::npos;
    }

    /*
     * De draken in de lucht en Naydra met de vloek vliegen een vaste route van het spel zelf. Meetrekken of namaken alsof het
     * een gewone vijand is, haalt ze van die route : bij SavageWind-Coop was de draak zo weg bij de tweede speler.
     */
    constexpr bool IsDragon(const char* name) { return name != nullptr && std::string_view(name).starts_with("Enemy_Dragon_"); }
    /* Het gevecht met Naydra houdt wel zijn gedeelde leven. */
    constexpr bool IsSkyDragon(const char* name) { return IsDragon(name) && !Has(name, "Grudge"); }

    /* Is leven 0 echt dood ? Niet bij skeletten en de Stalnox (die staan weer op) en eindbazen met een volgende fase. */
    constexpr bool DeathCounts(const char* name) {
        return !Has(name, "_Bone") && !Has(name, "Ganon") && !Has(name, "SiteBoss") && !Has(name, "_Boss");
    }

    /*
     * Hiervan mag een kopie gemaakt worden. Alleen gewone vijanden : geen bazen (buit voor allebei, zie loot_rules.hpp),
     * geen Guardians, geen losse hoofden, geen opdrachtsoorten en geen Yiga die zich vermomt.
     */
    constexpr bool Copyable(const char* name) {
        if (name == nullptr)
            return false;
        constexpr const char* Kinds[] = {
            "Enemy_Bokoblin_", "Enemy_Moriblin_", "Enemy_Lizalfos_", "Enemy_Chuchu_", "Enemy_Keese", "Enemy_Octarock",
            "Enemy_Wizzrobe_",
        };
        for (const char* no : { "_Bone", "_Head", "Quest", "_Npc", "Azito" })
            if (Has(name, no))
                return false;
        for (const char* kind : Kinds)
            if (std::string_view(name).substr(0, std::string_view(kind).size()) == kind)
                return true;
        return false;
    }

    /*
     * Zo lang na "leven 0" van de partner blijft onze kopie nog staan. Gemeten in de sessie van 22-12-2026 : de vlag kwam
     * 0,5 tot 3,9 s na leven 0, bij een Guardian 5,9 en 6,5 s. Komt er dan geen vlag, dan halen wij hem zelf weg.
     */
    constexpr std::uint64_t DeathWaitUs(const char* name, bool saved) {
        return saved ? 1000000 : Has(name, "Guardian") ? 8000000 : 4500000;
    }

    constexpr bool ValidMessage(int from, std::uint32_t hash, const char* name, int life, int maxLife) {
        return from > 0 && hash != 0 && std::string_view(name).substr(0, 6) == "Enemy_" && life > 0 && life <= maxLife && maxLife <= 1000000;
    }

}
