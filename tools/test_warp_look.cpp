// Oplossen en verschijnen bij een teleport (warp_look.hpp, Fader). Alles tijdens het bouwen gecontroleerd.
#include "../plugin/overlay/source/program/warp_look.hpp"

using namespace coop::warp_look;

namespace {
    constexpr bool Near(float a, float b) { return a - b < 0.01f && b - a < 0.01f; }

    constexpr bool Normal() {
        Fader f;
        bool ok = f.Level(5) == 0.0f && f.Leave(1000, OutMs) && !f.Leave(1100, OutMs);
        ok = ok && Near(f.Level(1325), 0.5f) && f.Now() == Phase::Out;
        f.Step(1649);
        ok = ok && f.Now() == Phase::Out;
        f.Step(1650);
        ok = ok && f.Now() == Phase::Gone && f.Level(9000) == 1.0f && !f.GoneTooLong(9000) && f.GoneTooLong(1650 + GoneMs);
        ok = ok && f.Appear(9000, InMs) && !f.Appear(9001, InMs) && f.Level(9000) == 1.0f && Near(f.Level(9350), 0.5f);
        f.Step(9700);
        return ok && f.Now() == Phase::None && f.Level(9700) == 0.0f;
    }
    /* De sprong ging niet door, en meteen weer weg : nergens een sprong in wat je ziet. */
    constexpr bool Turns() {
        Fader f;
        f.Leave(0, 1000);
        const float a = f.Level(400);
        bool ok = f.Appear(400, 1000) && Near(f.Level(400), a) && Near(f.Level(900), a / 2);
        const float b = f.Level(900);
        ok = ok && f.Leave(900, 1000) && Near(f.Level(900), b);
        return ok && Near(f.Level(1900), 1.0f);
    }
    constexpr bool FromNothing() {
        Fader f;
        bool ok = !f.Appear(10, InMs);
        f.AppearNew(10, InMs);
        ok = ok && f.Level(10) == 1.0f;
        f.Step(10 + InMs);
        return ok && f.Now() == Phase::None;
    }
    static_assert(Normal() && Turns() && FromNothing());
    static_assert(LandMs > 300 && AskMs < OutMs && OutJumpM < JumpM);
}

int main() { return 0; }
