#pragma once

#include <cstdint>
#include <string_view>

/* Voorwerpen van de kaart die een ander al had : zuivere regels, nagerekend door tools/test_objects_rules.cpp. */
namespace coop::objects_rules {

    inline constexpr std::uint64_t RetryEveryFrames = 60; /* ~2 s : zo vaak wordt de lijst doorlopen */

    /*
     * Na het weghalen nog eens kijken ? Alleen wat je opraapt. Een vijand heeft zijn eigen regels (buit, eigen exemplaar), en een
     * kist of mechanisme blijft staan.
     */
    constexpr bool LookAgain(std::string_view name) {
        return name.starts_with("Item_") || name.starts_with("Weapon_") || name.starts_with("PutRupee");
    }

    /* Lang genoeg voor twee rondes : bij de eerste kan de vlag net nog uit staan. */
    constexpr std::uint64_t LookUntil(std::uint64_t now) { return now + 2 * RetryEveryFrames + 1; }

}
