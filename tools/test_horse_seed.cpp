// Test van horse_seed.hpp en van de plaats in de kring (wild_horse_rules.hpp).
#include "../plugin/overlay/source/program/horse_seed.hpp"
#include "../plugin/overlay/source/program/wild_horse_rules.hpp"

#include <cmath>
#include <cstdio>
#include <set>

using namespace coop::horse_seed;
namespace rules = coop::wild_horse_rules;

static_assert(Period(-1) == 0 && Period(0) == 0 && Period(6) == 0 && Period(7) == 1 && Period(20) == 2);
static_assert(SessionDay(5, 9, true) == 9 && SessionDay(5, 9, false) == 5 && SessionDay(9, 5, true) == 9);
static_assert(!Known(0.0f, 0.0f) && Known(-767.6f, 1403.5f) && !Known(1e9f, 0.0f) && !Known(__builtin_nanf(""), 1.0f));
static_assert(rules::KindOf("Animal_Donkey_B") == rules::Kind::Placed && rules::KindOf("Animal_Donkey_C") == rules::Kind::Placed);
static_assert(SlotAt(1.0f, 0.0f, 1) == 0 && SlotAt(1.0f, 0.0f, 7) == 0);

static int s_Bad = 0;
static void Check(const char* what, bool ok) {
    std::printf("%s %s\n", ok ? "ok  " : "FOUT", what);
    s_Bad += !ok;
}
static unsigned Pick(std::uint32_t roll, unsigned n) { return static_cast<unsigned>((static_cast<std::uint64_t>(roll) * n) >> 32); }

int main() {
    bool ring = true, drift = true;
    std::set<std::uint32_t> looks;
    int horses = 0, three = 0, same = 0, picks = 0;
    int kinds[5] = {};
    for (const rules::Tag& t : rules::Tags) {
        const int count = 3 + static_cast<int>(Pick(Count(t.m_Pos[0], t.m_Pos[2]), 2));
        three += count == 3;
        for (int n = 1; n <= 4; n++)
            for (int i = 0; i < n; i++) {
                const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(n), x = 5.0f * std::sin(a), z = 5.0f * std::cos(a);
                ring &= SlotAt(x, z, n) == i && SlotAt(x * 0.8f + 0.9f, z * 0.8f - 0.9f, n) == i; /* al een meter gelopen */
                const float wx = t.m_Pos[0] + x, wz = t.m_Pos[2] + z;
                if (n == count) {
                    horses++;
                    looks.insert(LookOf(wx, wz, 0));
                    drift &= LookOf(std::nextafter(wx, 1e9f), std::nextafter(wz, -1e9f), 0) == LookOf(wx, wz, 0);
                }
            }
        for (unsigned i = 0; i < 4; i++)
            for (std::uint32_t p = 0; p < 20; p++) {
                const unsigned k = Pick(KindOf(t.m_Pos[0], t.m_Pos[2], p, i), 5);
                kinds[k]++;
                picks++;
                same += k == Pick(KindOf(t.m_Pos[0], t.m_Pos[2], p + 1, i), 5);
            }
    }
    Check("plaats in de kring bij 1 tot 4 paarden, ook na een meter lopen", ring);
    Check("een afrondingsverschil geeft dezelfde vacht", drift);
    Check("elk wild paard heeft zijn eigen vacht", static_cast<int>(looks.size()) == horses);
    Check("soms 3 en soms 4 paarden", three > 8 && three < 30);
    bool fair = true;
    for (const int k : kinds)
        fair &= k > picks / 5 * 8 / 10 && k < picks / 5 * 12 / 10;
    Check("elke soort komt ongeveer even vaak voor", fair);
    Check("een week later staan er andere", same < picks * 27 / 100);
    std::printf(s_Bad == 0 ? "alles goed\n" : "%d fout\n", s_Bad);
    return s_Bad != 0;
}
