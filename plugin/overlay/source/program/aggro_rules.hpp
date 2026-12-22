#pragma once

#include <string_view>

/*
 * Op wie is een vijand boos ? De keuze zelf staat in de server (tools/relay.py, AGGRO_RULES en aggro_choice). Die kent
 * geen namen van vijanden ; de plugin zegt er daarom bij of het een zware baas is (bericht EWNT). Een zware baas wisselt
 * minder snel van speler. Bazen uit een opdracht (Ganon, de Plagen) lopen niet via deze regel : encounters.cpp.
 */
namespace coop::aggro_rules {

    /* Begin van de naam (ActorInfo.product.sbyml, 1.9.0) : Lynel, Hinox en Stalnox, Talus, Molduga. */
    inline constexpr std::string_view HeavyBosses[] = { "Enemy_Lynel_", "Enemy_Giant_", "Enemy_Golem_", "Enemy_Sandworm" };

    constexpr bool IsHeavyBoss(const char* name) {
        if (name == nullptr)
            return false;
        const std::string_view n(name);
        if (n.starts_with("Enemy_Golem_Little"))
            return false; /* kleine Talus */
        for (const auto prefix : HeavyBosses)
            if (n.starts_with(prefix))
                return true;
        return false;
    }

}
