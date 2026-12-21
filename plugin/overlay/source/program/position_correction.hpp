#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace coop::enemy_life {
    struct PositionCorrection {
        float m_Fraction;
        float m_MaxStep;

        static PositionCorrection ForElapsed(std::uint64_t elapsedUs) {
            // Conserve la réponse à 30 Hz, en limitant le premier pas après une longue pause.
            const float seconds = static_cast<float>(std::min<std::uint64_t>(elapsedUs, 100000)) / 1000000.0f;
            return {1.0f - std::pow(0.7f, seconds * 30.0f), 7.5f * seconds};
        }

        float Fraction(float distance) const {
            return distance > 0.0f ? std::min(m_Fraction, m_MaxStep / distance) : 0.0f;
        }
    };
}
