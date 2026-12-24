/* Regels van de gedeelde bloedmaan : g++ -std=c++20 -fsyntax-only tools/test_moon_rules.cpp */
#include "../plugin/overlay/source/program/moon_rules.hpp"

using namespace coop::moon_rules;

/* Rode dag 5, dan middernacht : het spel laat de vlag nog 150 beelden aan. */
constexpr Wipe Night(int redDay, bool fadeAfter, int day, bool behind = false) {
    RedDay red;
    red.See(true, false, redDay);
    if (fadeAfter)
        red.See(true, true, day);
    red.See(false, false, day);
    return Judge(behind, red.Passed(day));
}
static_assert(Night(5, true, 6) == Wipe::Real);
static_assert(Night(5, false, 6) == Wipe::Real);                 /* geslapen */
static_assert(Night(5, false, 5) == Wipe::Unknown);              /* opnieuw geladen op de rode dag zelf */
static_assert(Night(5, false, 8) == Wipe::Unknown);
static_assert(Night(5, false, 3) == Wipe::Unknown);              /* oudere save */
static_assert(Night(5, true, 6, true) == Wipe::CatchUp);
static_assert(Night(0, true, 1) == Wipe::Real);

constexpr bool Postponed() { /* kasteel om middernacht : het spel begint een nieuwe rode dag */
    RedDay red;
    red.See(true, false, 5);
    red.See(true, false, 6);
    return !red.Passed(6) && red.Passed(7);
}
static_assert(Postponed());
constexpr bool Once() {
    RedDay red;
    red.See(true, false, 5);
    const bool first = red.Passed(6);
    red.Done();
    red.See(true, true, 6); /* dooft nog */
    return first && !red.Passed(6) && !red.Passed(7);
}
static_assert(Once());
static_assert(!RedDay {}.Passed(0));

static_assert(Stuck(179, 170) && !Stuck(179, 3) && !Stuck(0, 0) && !Stuck(3, 3));

static_assert(MayTurnRed(false, false, 28, 28, 1));
static_assert(!MayTurnRed(true, false, 28, 28, 1) && !MayTurnRed(false, true, 28, 28, 1));
static_assert(!MayTurnRed(false, false, 27, 28, 1));             /* een dag te vroeg rood is een dag te vroeg bloedmaan */
static_assert(!MayTurnRed(false, false, 28, 28, 0) && !MayTurnRed(false, false, 28, 28, -2));

int main() {}
