// Compiler et exécuter sur l'hôte avec un compilateur C++17.
#include "../plugin/overlay/source/program/position_correction.hpp"

#include <cassert>
#include <cstdio>

using coop::enemy_life::PositionCorrection;

float TimeToRegain(float gap, unsigned fps) {
    std::uint64_t last = 0;
    for (unsigned frame = 1; frame <= 4 * fps; ++frame) {
        const auto now = frame * 1000000ull / fps;
        const auto step = gap * PositionCorrection::ForElapsed(now - last).Fraction(gap);
        assert(step >= 0.0f && step <= 7.5f * (now - last) / 1000000.0f + 0.0001f);
        gap -= step;
        if (gap < 0.15f)
            return now / 1000000.0f;
        last = now;
    }
    return -1.0f;
}

int main() {
    assert(PositionCorrection::ForElapsed(0).Fraction(1.0f) == 0.0f);
    assert(PositionCorrection::ForElapsed(33333).Fraction(0.0f) == 0.0f);
    assert(std::fabs(PositionCorrection::ForElapsed(33333).Fraction(0.5f) - 0.3f) < 0.0001f);
    assert(std::fabs(PositionCorrection::ForElapsed(33333).m_MaxStep - 0.25f) < 0.0001f);
    assert(std::fabs(PositionCorrection::ForElapsed(2000000).m_MaxStep - 0.75f) < 0.0001f);

    const auto at15 = TimeToRegain(4.24f, 15);
    const auto at30 = TimeToRegain(4.24f, 30);
    const auto at60 = TimeToRegain(4.24f, 60);
    for (float time : {at15, at30, at60})
        assert(time >= 0.60f && time <= 0.67f);
    std::printf("4.24 m -> <0.15 m : 15 Hz %.3f s, 30 Hz %.3f s, 60 Hz %.3f s\n", at15, at30, at60);
}
