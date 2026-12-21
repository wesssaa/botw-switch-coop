#include "../plugin/overlay/source/program/switch_ai.hpp"

using coop::switch_ai::IsTimedPulse;
using coop::switch_ai::RestoreSwitchState;

static_assert(IsTimedPulse("SwitchTimeLimited"));
static_assert(!IsTimedPulse("SwitchTimer"));
static_assert(!IsTimedPulse("SwitchTimeLag"));
static_assert(!IsTimedPulse("SwitchHit"));
static_assert(RestoreSwitchState(true, false, 257, 1) == -1);
static_assert(RestoreSwitchState(true, false, 513, 0) == -1);
static_assert(RestoreSwitchState(false, true, 257, 1) == -1);
static_assert(RestoreSwitchState(false, false, 257, 1) == 1);
static_assert(RestoreSwitchState(false, false, 513, 0) == 0);
static_assert(RestoreSwitchState(false, false, 0, 1) == -1);

using coop::session::SpatialScope;

constexpr SpatialScope RutaVisit {3, 5};
static_assert(RutaVisit.Matches({3, 5}));
static_assert(!RutaVisit.Matches({4, 5}));
static_assert(!RutaVisit.Matches({3, 6}));
static_assert(!RutaVisit.Matches({}));
static_assert(!SpatialScope{}.Matches({}));
