/* Regels van boogschieten (minigame_archery_rules.hpp). Zonder compiler voor deze pc : aarch64-none-elf-g++ -std=gnu++23 -fsyntax-only, dan
   rekent hij alles met static_assert na. */
#include "../plugin/overlay/source/program/minigame_archery_rules.hpp"

#include <initializer_list>

using namespace coop::minigame_archery;
using coop::minigame_rules::Line;

constexpr float Dist(const float a[3], const float b[3]) {
    return __builtin_sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* De poort in MGAME draagt de punten : hooguit 200. */
constexpr int All() { int n = 0; for (int i = 0; i < TargetCount; i++) n += PointsOf(i); return n; }
static_assert(All() == 184 && All() <= 200);
static_assert(PlayMs == 120000);

/* Elk doel is een keer te zien, in zijn eigen golf, minstens tien seconden. */
constexpr bool Shown() {
    for (int i = 0; i < TargetCount; i++) {
        int full = 0;
        for (std::uint32_t ms = 0; ms < PlayMs + 1000; ms += 250) {
            const float size = SizeAt(i, ms);
            if (size < 0.0f || size > 1.0f || (size > 0.0f && WaveAt(ms) != i / SlotCount))
                return false;
            full += size == 1.0f;
        }
        if (full < 40)
            return false;
    }
    return SizeAt(0, PlayMs) == 0.0f && WaveAt(PlayMs) == -1 && SizeAt(0, 0) > 0.0f && SizeAt(TargetCount - 1, 0) == 0.0f;
}
static_assert(Shown());

/* Binnen bereik van een boog, voor Link, en elke golf op andere plekken. */
constexpr bool Placed() {
    const float fx = __builtin_sinf(StandYaw), fz = __builtin_cosf(StandYaw);
    for (int i = 0; i < TargetCount; i++) {
        const float* p = Spots[i].m_Pos;
        const float d = Dist(Stand, p), front = (p[0] - Stand[0]) * fx + (p[2] - Stand[2]) * fz;
        if (d < 15.0f || d > 115.0f || front < 0.85f * d || (i >= SlotCount && Dist(p, Spots[i - SlotCount].m_Pos) < 1.0f))
            return false;
    }
    return true;
}
static_assert(Placed());

/* Een rechte pijl in stappen van 4,5 m van de borst naar het doel, `up` meter te hoog. */
constexpr int Shoot(int target, std::uint32_t ms, float up) {
    float to[3] = {}, from[3] = { Stand[0], Stand[1] + 1.3f, Stand[2] };
    PosAt(target, ms, to);
    to[1] += up;
    const float n = Dist(from, to);
    float a[3] = { from[0], from[1], from[2] };
    for (float d = 4.5f; d < n + 9.0f; d += 4.5f) {
        const float b[3] = { from[0] + (to[0] - from[0]) * d / n, from[1] + (to[1] - from[1]) * d / n, from[2] + (to[2] - from[2]) * d / n };
        int best = -1;
        float part = 2.0f;
        for (int i = target / SlotCount * SlotCount; i < target / SlotCount * SlotCount + SlotCount; i++)
            if (const float t = HitPart(i, ms, a, b); t >= 0.0f && t < part) {
                best = i;
                part = t;
            }
        if (best >= 0)
            return best;
        for (int i = 0; i < 3; i++)
            a[i] = b[i];
    }
    return -1;
}
/* Op elk moment is elk doel te raken en staat er geen ander voor ; er ruim overheen is mis, en buiten zijn tijd ook. */
constexpr bool Hits(int first) {
    for (int i = first; i < first + SlotCount; i++) {
        const std::uint32_t start = static_cast<std::uint32_t>(i / SlotCount) * WaveMs;
        for (std::uint32_t in = 2500; in < 14000; in += 3800)
            if (Shoot(i, start + in, 0.0f) != i)
                return false;
        const float r = Radius[static_cast<int>(Slots[i % SlotCount].m_Kind)];
        if (Shoot(i, start + 5000, r * 0.9f) != i || Shoot(i, start + 5000, r * 1.3f) == i || Shoot(i, start + WaveMs - 100, 0.0f) >= 0)
            return false;
    }
    return true;
}
static_assert(Hits(0) && Hits(8) && Hits(16) && Hits(24));
static_assert(Hits(32) && Hits(40) && Hits(48) && Hits(56));

/* De server beslist ; zonder antwoord telt hij na drie seconden, en een laat antwoord geldt nog. */
constexpr bool Decides() {
    Board b;
    if (!b.Take(5, false, 1000) || b.Take(5, false, 1001) || b.Points() != 0 || b.Ask(1100) != -1)
        return false;
    if (b.Ask(1700) != 5 || b.Ask(1800) != -1 || !b.Decide(5, true) || b.Decide(5, true) || b.Points() != 5)
        return false;
    if (!b.Take(6, false, 2000) || !b.Decide(6, false) || b.Points() != 5 || b.Take(6, false, 2100))
        return false;
    if (!b.Decide(7, false) || b.Take(7, false, 2100) || b.Of(7) != Owner::Other)
        return false;
    if (!b.Take(8, true, 3000) || b.Points() != 7)
        return false;
    if (!b.Take(9, false, 3000) || b.Ask(6000) != -1 || b.Points() != 9 || !b.Decide(9, false) || b.Points() != 7)
        return false;
    b.Clear();
    return b.Points() == 0 && b.Of(5) == Owner::Free;
}
static_assert(Decides());

constexpr bool Ranks() {
    Line l[4] = { { 0, 0, 120000, 10, true, false }, { 2, 0, 120000, 30, true, false }, { 3, 0, 90000, 90, false, true }, { 4, 0, 120000, 10, true, false } };
    RankPoints(l, 4);
    if (l[0].m_Id != 2 || l[0].m_Place != 1 || l[1].m_Place != 2 || l[2].m_Place != 2 || l[3].m_Id != 3 || l[3].m_Place != 0)
        return false;
    Line p[2] = { { 0, 0, 100, 1, false, false }, { 2, 0, 100, 4, false, false } };
    RankPoints(p, 2);
    return p[0].m_Id == 2 && p[0].m_Place == 0;
}
static_assert(Ranks());

/* Alleen met een compiler voor deze pc : de regels voor de server. */
int main() {
    int fails = 0;
    char out[64];
    Hit h { 4000000000u, 2, 63, 0 };
    fails += WriteHit("boog1", h, out, sizeof(out)) == 0 || std::strcmp(out, "MGHIT boog1 4000000000 2 63\n") != 0;
    fails += !ReadHit("MGHIT 3 boog1 4000000000 2 63", "boog1", h) || h.m_From != 3 || h.m_Run != 4000000000u || h.m_Round != 2 || h.m_Target != 63;
    for (const char* bad : { "MGHIT 3 boog1 7 1 64", "MGHIT 3 boog1 7 1 -1", "MGHIT 3 boog1 0 1 4", "MGHIT 0 boog1 7 1 4", "MGHIT 3 surf1 7 1 4", "MGHIT 3 boog1 7 1", "MGHIT 3 boog1 7 1 4 5" })
        fails += ReadHit(bad, "boog1", h);
    std::printf(fails == 0 ? "alles goed\n" : "%d fout\n", fails);
    return fails;
}
