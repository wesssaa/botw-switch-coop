#pragma once

#include <cstdint>
#include <cstring>

#include "puzzle_names.hpp"
#include "solo_rules.hpp"

/* Welke dingen een brand delen en wanneer die gemeld wordt (burning.hpp). */
namespace coop::burning {

    constexpr std::uint64_t RepeatFrames = 60, StaleFrames = 180, MaxAgeFrames = 60;

    constexpr bool ShouldSend(int fire, int told, std::uint64_t now, std::uint64_t sentAt) {
        return fire != told || (fire > 0 && now - sentAt >= RepeatFrames);
    }

    constexpr bool IsShared(const char* name) {
        if (coop::puzzle_names::IsPersonal(name) || coop::solo_rules::IsSolo(name)) /* eigen Lynel : brandt alleen hier */
            return false;
        static constexpr const char* Prefixes[] = { "Enemy_", "Obj_Tree", "SignalFireWood", "Kibako", "Barrel" };
        for (const char* p : Prefixes)
            if (std::strncmp(name, p, std::strlen(p)) == 0)
                return true;
        return coop::puzzle_names::IsRemembered(name);
    }

}
