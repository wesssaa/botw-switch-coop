// Test van beam_rules.hpp : bij het compileren al uitgevoerd (static_assert).
#include "../plugin/overlay/source/program/beam_rules.hpp"

using namespace coop::beam_rules;

constexpr std::uint64_t S = 1000000;

// Stil op 0,7 m van de schutter : na een seconde hangt het.
static_assert([] {
    Stuck s;
    const float p[3] = { 1.0f, 2.0f, 3.0f };
    return !s.See(7, p, 0.7f, 5 * S) && !s.See(7, p, 0.7f, 5 * S + S / 2) && s.See(7, p, 0.7f, 6 * S);
}());
// In rust op de schutter : nooit, hoe lang ook.
static_assert([] {
    Stuck s;
    const float p[3] = {};
    for (int i = 0; i < 100; i++)
        if (s.See(7, p, 0.0f, i * S))
            return false;
    return true;
}());
// Vliegt, of loopt met zijn schutter mee : nooit.
static_assert([] {
    Stuck s;
    float p[3] = {};
    for (int i = 0; i < 100; i++) {
        p[0] += 0.2f;
        if (s.See(7, p, 0.7f, i * S))
            return false;
    }
    return true;
}());
// Een ander schot op dezelfde plek begint opnieuw.
static_assert([] {
    Stuck s;
    const float p[3] = {};
    return !s.See(7, p, 0.7f, S) && !s.See(8, p, 0.7f, 3 * S) && s.See(8, p, 0.7f, 4 * S);
}());

int main() { return 0; }
