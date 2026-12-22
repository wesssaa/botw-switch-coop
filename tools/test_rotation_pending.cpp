#include "../plugin/overlay/source/program/rotation_pending.hpp"

using coop::beast_rotate::PendingRotation;

constexpr bool TestPendingRotation() {
    PendingRotation drums[3] = {{1, 2}, {0, 3}, {1, 1}};
    drums[0].OnTarget(false, 0);
    if (drums[0].mask != -1 || drums[0].quarter != -1)
        return false;
    drums[1].OnTarget(true, 1);
    drums[1].OnTarget(true, -1);
    if (drums[1].mask != 1 || drums[1].quarter != 3)
        return false;
    if (drums[2].mask != 1 || drums[2].quarter != 1)
        return false;
    drums[2] = {};
    drums[2].OnTarget(true, 1);
    return drums[2].mask == -1 && drums[2].quarter == -1;
}

static_assert(TestPendingRotation());
