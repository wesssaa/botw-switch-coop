/* Kampvuur doven en overnemen (campfire_rules.hpp). Alles wordt tijdens het compileren nagerekend : -fsyntax-only -std=gnu++23. */
#include "../plugin/overlay/source/program/campfire_rules.hpp"

using namespace coop::campfire;

/* Overnemen : alleen vuur dat de maker niet als uit of op meldde. */
static_assert(!MayAdopt(150, 150, false));
static_assert(MayAdopt(151, 150, false));
static_assert(!MayAdopt(151, 150, true));
static_assert(!MayAdopt(1000000, 150, true));

/* Onbrandbaar tot de tijd om is, wat er ook gemeten wordt. */
static_assert(NextDamp(100, 250, 0, false) == DampStep::Wait);
static_assert(NextDamp(249, 250, 0, true) == DampStep::Wait);
static_assert(NextDamp(250, 250, 0, false) == DampStep::Lift);
/* Daarna : meteen weer aan = vanzelf, later = een speler. */
static_assert(NextDamp(256, 250, 250, true) == DampStep::Again);
static_assert(NextDamp(256, 250, 250, false) == DampStep::Wait);
static_assert(NextDamp(280, 250, 250, true) == DampStep::Again);
static_assert(NextDamp(281, 250, 250, true) == DampStep::Done);
static_assert(NextDamp(281, 250, 250, false) == DampStep::Done);

static_assert(LongerDamp(DampFrames) == 300);
static_assert(LongerDamp(MaxDampFrames) == MaxDampFrames);

/* Hout dat na elke tijd vanzelf weer vlam vat (gemeten elke 6 beelden) : in een half uur hoogstens een paar keer aan, en
   nooit langer dan een meting. Hout dat uit blijft is na een keer klaar en weer gewoon brandbaar. */
constexpr int Relights(bool stubborn, bool& done) {
    std::uint64_t until = DampFrames, lifted = 0, span = DampFrames;
    int count = 0;
    done = false;
    for (std::uint64_t now = 6; now < 54000 && !done; now += 6)
        switch (NextDamp(now, until, lifted, stubborn && lifted != 0)) {
            case DampStep::Lift: lifted = now; break;
            case DampStep::Again: count++; span = LongerDamp(span); until = now + span; lifted = 0; break;
            case DampStep::Done: done = true; break;
            case DampStep::Wait: break;
        }
    return count;
}
constexpr bool Course() {
    bool done = false;
    if (Relights(false, done) != 0 || !done)
        return false;
    const int n = Relights(true, done);
    return !done && n > 4 && n < 30;
}
static_assert(Course());

int main() { return 0; }
