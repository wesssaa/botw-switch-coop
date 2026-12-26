// Pijlen van de partner (arrow_rules.hpp).
// Alles wordt tijdens het compileren nagerekend : -fsyntax-only met de Switch-compiler is genoeg (C++23).
#include "../plugin/overlay/source/program/arrow_rules.hpp"

using namespace coop::arrow_rules;

constexpr bool Near(float a, float b, float eps = 0.01f) { return a - b < eps && b - a < eps; }

static_assert(KindOf("NormalArrow") == Normal && KindOf("BombArrow_A") == Bomb && KindOf("AncientArrow") == Ancient);
static_assert(KindOf("BombArrow") == -1 && KindOf("CoopShot_FireArrow") == -1 && KindOf("") == -1 && KindOf("BrightArrow") == -1);
static_assert(VolleyOf("Weapon_Bow_001", false) == 1 && VolleyOf("Weapon_Bow_028", false) == 3 && VolleyOf("Weapon_Bow_027", true) == 5
              && VolleyOf("Weapon_Bow_027", false) == 1 && VolleyOf("Weapon_Bow_003", true) == 3 && VolleyOf("", false) == 1);

// Vuurpijl die in de vlucht verdwijnt : een haard, niet twee. Een volgende pijl op hetzelfde adres telt weer.
constexpr bool OneFire() {
    GoneArrow g;
    if (g.Known(0, 0) || g.Known(0x1000, 5))
        return false;
    g.Reported(0x1000, 100);
    if (!g.Known(0x1000, 100) || !g.Known(0x1000, 130) || g.Known(0x2000, 100) || g.Known(0x1000, 500))
        return false;
    g.Appeared(0x2000);
    if (!g.Known(0x1000, 101))
        return false;
    g.Appeared(0x1000);
    return !g.Known(0x1000, 101);
}
static_assert(OneFire());

// Bompijl : alleen toestand 4 is een ontploffing ; regen, natheid en water houden hem tegen.
static_assert(LookBomb({}) == BombLive && LookBomb({ 2, 2 }) == BombLive);
static_assert(LookBomb({ 4, 0 }) == BombExploded && LookBomb({ 3, 0 }) == BombLive);
static_assert(LookBomb({ 4, 4 }) == BombExploded && LookBomb({ 2, 4 }) == BombExploded && LookBomb({ 4, 4, 1.0f, 1.0f }) == BombExploded);
static_assert(LookBomb({ 0, 0, 0.02f }) == BombDud && LookBomb({ 2, 2, 0.02f }) == BombLive && LookBomb({ 2, 2, 0.5f }) == BombDud, "regen");
static_assert(LookBomb({ 0, 0, 0.0f, 0.7f }) == BombLive && LookBomb({ 2, 2, 0.0f, 0.8f }) == BombDud, "nat");
static_assert(LookBomb({ 2, 2, 0.0f, 0.0f, 1.0f, 0 }) == BombDud && LookBomb({ 2, 2, 0.0f, 0.0f, 1.0f, 2 }) == BombLive, "water");
static_assert(BlastWhenGone(BombLive, 600) && BlastWhenGone(BombUnread, 600) && !BlastWhenGone(BombDud, 600) && !BlastWhenGone(BombLive, 3000));
constexpr float Still[3] = {}, Fast[3] = { 0.0f, -20.0f, 0.0f };
static_assert(DudImpact(Bomb, Still) && !DudImpact(Bomb, Fast) && !DudImpact(Normal, Still));

constexpr float V[3] = { 3.0f, 4.0f, 12.0f }, Far[3] = { 0.0f, 0.0f, 90.0f };
static_assert(Near(Length(V), 13.0f) && Near(Length(Far), 90.0f, 0.1f));

constexpr float Chest[3] = { 10.0f, 1.3f, 5.0f };
constexpr bool Ours(float px, float py, float pz, float x, float y, float z) {
    const float prev[3] = { px, py, pz }, pos[3] = { x, y, z };
    return FromBow(Chest, prev, pos);
}
static_assert(Ours(10.0f, 1.4f, 7.0f, 10.0f, 1.4f, 9.0f), "recht vooruit");
static_assert(Ours(10.6f, 1.4f, 7.0f, 11.2f, 1.4f, 9.0f), "zijpijl van een waaier");
static_assert(Ours(10.0f, 1.4f, 15.0f, 10.0f, 1.4f, 18.0f), "traag beeld : pas ver weg voor het eerst gezien");
static_assert(!Ours(10.0f, 1.4f, 18.0f, 10.0f, 1.4f, 15.0f), "komt op Link af");
static_assert(!Ours(16.0f, 1.4f, 15.0f, 16.0f, 1.4f, 18.0f), "vliegt 6 m naast Link langs");
static_assert(!Ours(10.0f, 1.4f, 5.9f, 10.2f, 1.4f, 6.0f), "nog op de boog");
static_assert(!Ours(10.0f, 0.0f, 9.0f, 10.0f, 0.0f, 9.01f), "ligt in de grond");

constexpr bool Hits(float x, float y, float z) {
    const float before[3] = { 0.0f, 0.0f, 2.0f }, move[3] = { x, y, z };
    return Stopped(move, before);
}
static_assert(Hits(0.0f, 0.0f, 0.0f) && Hits(0.3f, 0.0f, 0.0f), "stil, of vast in een lopende vijand");
static_assert(!Hits(0.0f, -0.05f, 2.0f) && !Hits(0.0f, 0.0f, 0.1f), "vliegt, ook in vertraagd beeld");

// 60 m/s, 20 berichten per seconde met 20 ms schommeling : elk beeld vooruit, nooit terug en nooit ver naast de echte plek.
constexpr bool Flies() {
    Path p;
    const float v[3] = { 0.0f, 0.0f, 60.0f };
    float pos[3] = {}, at[3] = {}, last = -1.0f;
    p.Start(pos, v, 1000);
    std::uint64_t next = 1050;
    for (std::uint64_t now = 1000; now < 2000; now += 33) {
        if (now >= next) {
            const std::uint64_t sent = next - (next / 50 % 2 ? 20 : 0);
            pos[2] = static_cast<float>(sent - 1000) * 0.06f;
            p.Push(pos, v, now);
            next += 50;
        }
        p.At(now, at);
        if (at[2] <= last || at[2] > static_cast<float>(now - 1000) * 0.06f + 0.5f || at[2] < static_cast<float>(now - 1000) * 0.06f - 6.0f)
            return false;
        last = at[2];
    }
    return !p.Landed(5000);
}
static_assert(Flies());

// Inslag : het laatste stuk nog afvliegen, dan precies op de plek ; zonder bericht vliegt hij niet eindeloos door.
constexpr bool Lands() {
    Path p;
    const float from[3] = {}, v[3] = { 0.0f, 0.0f, 60.0f }, hit[3] = { 0.0f, 0.0f, 9.0f };
    float at[3] = {};
    p.Start(from, v, 1000);
    p.At(9000, at);
    if (!Near(at[2], 15.0f))
        return false;
    p.Land(hit, 1050); /* de kopie is op 3 m : nog 6 m, dus 100 ms */
    p.At(1100, at);
    if (p.Landed(1100) || !Near(at[2], 6.0f, 0.1f) || !p.Landed(1151))
        return false;
    p.At(1200, at);
    return at[2] == 9.0f;
}
static_assert(Lands());

// Matrix : z langs de vlucht, assen loodrecht en rechtshandig, ook recht omlaag.
constexpr bool Frame(float x, float y, float z) {
    Path p;
    const float pos[3] = { 1.0f, 2.0f, 3.0f }, v[3] = { x, y, z };
    float m[12] = {};
    p.Start(pos, v, 0);
    p.Matrix(0, m);
    const float a[3] = { m[0], m[4], m[8] }, b[3] = { m[1], m[5], m[9] }, c[3] = { m[2], m[6], m[10] };
    const float cross[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
    return Near(Length(a), 1.0f) && Near(Length(b), 1.0f) && Near(Length(c), 1.0f) && Near(Dot(a, b), 0.0f) && Near(Dot(a, c), 0.0f)
        && Near(Dot(cross, c), 1.0f) && Near(Dot(c, v), Length(v), 0.1f) && m[3] == 1.0f && m[7] == 2.0f && m[11] == 3.0f;
}
static_assert(Frame(0.0f, 0.0f, 50.0f) && Frame(-30.0f, 10.0f, 5.0f) && Frame(0.0f, -40.0f, 0.0f) && Frame(1.0f, 40.0f, 0.5f));
static_assert(Frame(0.0f, 0.0f, 1.0f));

int main() { return 0; }
