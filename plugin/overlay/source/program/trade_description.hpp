#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace coop::transfers {

    inline void DescribeItem(char* out, std::size_t capacity, const char* label, int count,
                             int durability, std::uint32_t modFlags, int modValue, bool english = false) {
        if (durability <= 0) {
            std::snprintf(out, capacity, "%d × %s", count, label);
            return;
        }
        // Het spel bewaart de duurzaamheid van wapens x100 (2000 = 20) ; afgerond naar boven, zoals een treffer telt.
        durability = (durability + 99) / 100;

        // Types du modificateur d'équipement natif. Le bit de palier peut accompagner chaque type.
        constexpr std::uint32_t GoldTier = 0x80000000;
        const auto type = modFlags & ~GoldTier;
        if (type == 0) {
            std::snprintf(out, capacity, "%s · Dur. %d", label, durability);
            return;
        }

        char bonus[48];
        switch (type) {
            case 0x001: std::snprintf(bonus, sizeof(bonus), english ? "Attack %+d" : "Aanval %+d", modValue); break;
            case 0x002: std::snprintf(bonus, sizeof(bonus), english ? "Durability %+d" : "Duurzaamheid %+d", modValue); break;
            case 0x004: std::snprintf(bonus, sizeof(bonus), "%s", english ? "Critical hit" : "Kritieke treffer"); break;
            case 0x008: std::snprintf(bonus, sizeof(bonus), "%s", english ? "Long throw" : "Ver gooien"); break;
            case 0x010: std::snprintf(bonus, sizeof(bonus), english ? "Multishot ×%d" : "Schoten ×%d", modValue); break;
            case 0x040: std::snprintf(bonus, sizeof(bonus), "%s", english ? "Quick shot" : "Snel schieten"); break;
            case 0x100: std::snprintf(bonus, sizeof(bonus), english ? "Defense %+d" : "Verdediging %+d", modValue); break;
            default: std::snprintf(bonus, sizeof(bonus), "Bonus %x/%d", type, modValue); break;
        }
        // Le bonus et la durabilité restent visibles si le bandeau tronque un nom long.
        std::snprintf(out, capacity, "%s%s · Dur. %d · %s", bonus,
                      (modFlags & GoldTier) != 0 ? (english ? " (gold)" : " (or)") : "", durability, label);
    }

}
