#pragma once

namespace coop::beast_rotate {
    // Ces deux valeurs appartiennent au dernier angle atteint, pour une seule partie.
    struct PendingRotation {
        int mask = -1;
        int quarter = -1;

        constexpr void OnTarget(bool sameAngle, int newMask) {
            if (!sameAngle) {
                mask = quarter = -1;
            } else if (mask >= 0 && newMask >= 0) {
                mask = newMask;
            }
        }
    };
}
