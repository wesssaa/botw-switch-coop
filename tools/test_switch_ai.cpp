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

/* Tijdschakelaar waar een van beiden op staat. */
using coop::switch_ai::PulseHold;
constexpr bool HoldWorks() {
    PulseHold p;
    if (p.Observe(false, 1000) || !p.Observe(true, 2000))
        return false;
    p.m_SentUs = 2000;
    if (p.Observe(true, 3000) || !p.Observe(true, 2000 + PulseHold::RefreshUs) || !p.Keeps(false) || p.Keeps(true))
        return false;
    p.m_PartnerUs = 5000;
    if (p.ByPartner(6000)) /* wij staan er zelf op : het spel houdt hem al aan */
        return false;
    if (!p.Observe(false, 7000) || p.Observe(false, 8000) || p.Keeps(false))
        return false;
    return p.ByPartner(6000) && !p.ByPartner(5000 + PulseHold::LeaseUs);
}
static_assert(HoldWorks());
