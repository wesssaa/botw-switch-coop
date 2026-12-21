#pragma once

#include <algorithm>

namespace coop::status {
    constexpr int SharedMealGain(int life, int maxLife, int incoming) {
        /* Les coeurs jaunes peuvent porter la vie au-dessus du maximum permanent. */
        return std::min(incoming, std::max(0, maxLife - life));
    }
}
