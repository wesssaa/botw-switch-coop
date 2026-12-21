// Vérification à la compilation : aarch64-none-elf-g++ -std=c++17 -fsyntax-only tools/test_remote_pad_aim.cpp
#include "../plugin/overlay/source/program/remote_pad_aim.hpp"

using Pad = coop::input_inject::RemotePadAim;
constexpr auto Hold = Pad::Guard | Pad::ZR;
constexpr auto Release = Pad::Guard | Pad::Fire;
constexpr auto Cancel = Pad::B | Pad::ZR;

constexpr bool WatchdogCancelsBeforeReleasing() {
    Pad pad;
    const auto aiming = pad.Apply(100, Hold | (1ull << 44), 190);
    const auto stalled = pad.Apply(200, Hold | (1ull << 44), 190);
    return aiming.useSticks && stalled.buttons == Pad::ZR && !stalled.useSticks
        && pad.Apply(2000, Hold, 190).buttons == Cancel
        && pad.Apply(2200, Release, 2400).buttons == Cancel
        && pad.Apply(2410, Release, 2400).buttons == 0;
}

constexpr bool ExplicitReleaseAndLegacyInput() {
    Pad pad;
    return pad.Apply(100, Release, 300).buttons == 0
        && pad.Apply(180, Hold, 270).buttons == Pad::ZR
        && pad.Apply(260, Release, 600).buttons == 0
        && pad.Apply(340, Release, 600).buttons == 0
        && pad.Apply(420, 0x1, 600).buttons == 0x1;
}

constexpr bool NeutralCommandCancels() {
    Pad pad;
    return pad.Apply(100, Hold, 190).buttons == Pad::ZR
        && pad.Apply(180, Pad::Guard, 530).buttons == Cancel
        && pad.Apply(260, 0x1, 600).buttons == Cancel
        && pad.Apply(600, Pad::Guard, 680).buttons == 0;
}

static_assert(WatchdogCancelsBeforeReleasing());
static_assert(ExplicitReleaseAndLegacyInput());
static_assert(NeutralCommandCancels());
