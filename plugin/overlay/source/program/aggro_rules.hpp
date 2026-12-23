#pragma once

#include <initializer_list>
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

    /* Animatiereeks waaraan te zien is dat een vijand een speler gezien heeft of vecht : dezelfde woorden als in de server
       (AGGRO_RULES : gevecht, aanval en gezien). */
    constexpr bool IsFightSequence(const char* sequence) {
        if (sequence == nullptr)
            return false;
        const std::string_view n(sequence);
        for (const std::string_view part : { "Attack", "Battle", "DrawWeapon", "Howl", "FireBall", "ArrowReload", "ArrowDraw", "ArrowShoot",
                 "Rebound", "GrabAndShoot", "BeamSmall", "Throw_Ice_Bullet", "Thunder", "Notice", "Angry", "ViewTerror", "WaitThreat",
                 "BlownOff", "Damage" })
            if (n.find(part) != std::string_view::npos)
                return true;
        return n == "Find";
    }

}
