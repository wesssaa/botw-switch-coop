/* Bomen die blijven hangen tijdens het vallen (stuck_trees.hpp). Alleen compileren : -std=gnu++23 -fsyntax-only. */
#include "../plugin/overlay/source/program/stuck_trees.hpp"

using coop::trees::StuckTrees;

/* Gezien van from tot en met to, elke zes beelden ; het beeld waarop hij weg mag, of 0. */
constexpr std::uint64_t Run(StuckTrees& s, std::uint32_t hash, std::uint64_t from, std::uint64_t to) {
    for (std::uint64_t f = from; f <= to; f += 6)
        if (s.See(hash, f))
            return f;
    return 0;
}

constexpr bool NormalFall() { StuckTrees s; return Run(s, 7, 1000, 1150) == 0; }
constexpr bool Hangs() { StuckTrees s; return Run(s, 7, 1000, 2000) == 1300; }
constexpr bool AfterGap() { StuckTrees s; Run(s, 7, 1000, 1200); return Run(s, 7, 1300, 1590) == 0 && Run(s, 7, 1594, 1700) == 1600; }
constexpr bool AfterLoad() { StuckTrees s; Run(s, 7, 1000, 1294); s.Clear(); return !s.See(7, 1300); }
constexpr bool Many() {
    StuckTrees s;
    for (std::uint32_t h = 1; h <= 40; h++)
        s.See(h, 1000);
    bool ok = true;
    for (std::uint64_t f = 1006; f <= 1300; f += 6)
        for (std::uint32_t h = 1; h <= 40; h++)
            ok = ok && !(s.See(h, f) && f < 1300);
    return ok && s.See(1, 1306) && s.See(32, 1306) && !s.See(40, 1306);
}
static_assert(NormalFall());
static_assert(Hangs());
static_assert(AfterGap());
static_assert(AfterLoad());
static_assert(Many());
int main() { return 0; }
