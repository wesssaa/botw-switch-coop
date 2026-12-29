// Elkaar raken : wanneer en waar raakt een slag, vuur/ijs/stroom en aanrijden (pvp_swings.hpp, pvp_geom.hpp).
// zig c++ -std=c++23 -O1 tools/test_pvp_swings.cpp -o test && ./test
#include "../plugin/overlay/source/program/pvp_swings.hpp"

#include <cstdio>

using namespace coop::pvp;
using namespace coop::pvp::swings;

static int s_Failed = 0;
static void Check(const char* what, bool ok) {
    std::printf("%s %s\n", ok ? "OK   " : "FOUT ", what);
    s_Failed += !ok;
}

static const float Me[3] = { 100, 50, 200 }, Left[2] = { 1, 0 }, North[2] = { 0, 1 };

// Speler op deg graden (plus is links), op afstand flat, dy hoger.
static bool Hits(std::uint8_t code, char kind, float deg, float flat, float dy = 0.0f) {
    const float r = deg / 57.29578f;
    const float feet[3] = { Me[0] + std::sin(r) * flat, Me[1] + dy, Me[2] + std::cos(r) * flat };
    return geom::InArc(Me, Left, North, feet, Reach(kind), Of(code, kind).m_Arc);
}

// Eerste en laatste ms waarop de slag raakt bij zoveel ms per beeld ; from -1 : nooit.
static void Window(std::uint8_t code, char kind, int step, int& from, int& to) {
    const Swing s = Of(code, kind);
    bool checked = false;
    from = to = -1;
    for (int ms = 0; ms < 6000; ms += step) {
        const Phase p = PhaseAt(s, static_cast<std::uint64_t>(ms), checked);
        if (p == Phase::Over)
            break;
        if (p != Phase::Hits)
            continue;
        checked = true;
        if (from < 0)
            from = ms;
        to = ms;
    }
}

int main() {
    constexpr std::uint8_t Cuts[] = { CutS1, CutS2, CutS3, CutSF, CutDash, CutFall, CutJump, CutCharge, CutChargeF, LswordSpin, CutRush, CutRushFinish,
        CutAfterJust, CutS4, CutNinja, CutAfterJump, RideCut, RideCutJump, CutJumpLand, CutFallLand, RideCutLeft };
    constexpr char Kinds[] = { 's', 'l', 'p' };

    int cuts = 0;
    for (int c = 0; c < 256; c++)
        cuts += IsCut(static_cast<std::uint8_t>(c));
    Check("alleen echte slagen : niets bij afketsen, pakken, wegbergen, gooien, springen of lopen", cuts == static_cast<int>(sizeof(Cuts)) && !IsCut(0)
        && !IsCut(26) && !IsCut(75) && !IsCut(76) && !IsCut(58) && !IsCut(10));

    bool always = true, behind = true, far = true, high = true, front = true;
    for (const auto c : Cuts)
        for (const char k : Kinds) {
            for (const int step : { 16, 33, 50, 83, 200, 450 }) {
                int from, to;
                Window(c, k, step, from, to);
                always = always && from >= 0 && from >= static_cast<int>(FrameMs(Of(c, k).m_From));
            }
            far = far && !Hits(c, k, 0, 4.2f) && !Hits(c, k, 90, 4.2f) && !Hits(c, k, -90, 4.2f);
            high = high && !Hits(c, k, 0, 1.5f, 2.2f) && !Hits(c, k, 0, 1.5f, -3.0f);
            const bool round = Of(c, k).m_Arc.m_ToDeg >= 180.0f;
            behind = behind && (Hits(c, k, 180, 2.0f) == round || IsRide(c));
            front = front && (IsRide(c) || Hits(c, k, 0, 1.6f));
        }
    Check("elke slag van elk wapen raakt minstens een keer, ook bij 2 beelden per seconde, en nooit te vroeg", always);
    Check("elke slag op de grond raakt iemand 1,6 m voor Link", front);
    Check("geen slag raakt iemand op 4,2 m", far);
    Check("geen slag raakt iemand 2,2 m hoger of 3 m lager", high);
    Check("achter Link raakt alleen een draaiaanval", behind);

    int from, to;
    Window(CutS1, 's', 33, from, to);
    Check("zwaard, eerste slag : meteen, en na 0,2 s voorbij", from == 0 && to <= 205);
    Window(CutS1, 'p', 33, from, to);
    Check("speer : heel kort", from == 0 && to <= 140);
    Window(CutS1, 'l', 33, from, to);
    Check("tweehandig : pas na ruim een halve seconde uithalen", from >= 530 && to <= 775);
    Window(CutCharge, 'l', 33, from, to);
    Check("uitgeput : twee stukken", from >= 160 && to >= 1050 && PhaseAt(Of(CutCharge, 'l'), 800, true) == Phase::Between);
    Window(LswordSpin, 'l', 33, from, to);
    Check("ronddraaien : na het opladen, tot hij stopt", from >= 1260 && to > 3900);

    Check("zwaard : 2 m links en rechts voor", Hits(CutS1, 's', 60, 2.0f) && Hits(CutS1, 's', -80, 2.0f));
    Check("speer steekt : niet opzij, wel recht vooruit en verder dan het zwaard", !Hits(CutS1, 'p', 45, 2.5f) && Hits(CutS1, 'p', 0, 3.7f) && !Hits(CutS1, 's', 0, 3.7f));
    Check("bereik : zwaard < tweehandig < speer", Reach('s') < Reach('l') && Reach('l') < Reach('p') && Hits(CutS1, 'l', 0, 3.4f) && !Hits(CutS1, 's', 0, 3.4f));
    Check("tegen elkaar aan : ook schuin raak", Hits(CutS1, 'p', 40, 0.6f));

    bool sides = true;
    for (const char k : Kinds)
        for (int deg = 45; deg <= 120; deg += 15)
            sides = sides && Hits(RideCut, k, static_cast<float>(-deg), 2.2f, -1.5f) && !Hits(RideCut, k, static_cast<float>(deg), 2.2f, -1.5f)
                && Hits(RideCutLeft, k, static_cast<float>(deg), 2.2f, -1.5f) && !Hits(RideCutLeft, k, static_cast<float>(-deg), 2.2f, -1.5f);
    Check("in het zadel : code 28 alleen rechts, 191 alleen links, tot iemand op de grond", sides);
    Check("van de grond naar iemand op een paard", Hits(CutS1, 's', 0, 1.5f, 1.4f) && Hits(CutS1, 'p', 0, 2.5f, 1.4f));
    Check("sprongslag : ook wie lager staat", Hits(CutJump, 's', 0, 1.5f, -2.0f) && Hits(RideCutJump, 'l', 0, 1.5f, -2.4f) && !Hits(CutS1, 's', 0, 1.5f, -2.0f));

    const float zero[2] = { 0, 0 }, feet[3] = { 100, 50, 201 };
    Check("onbekende kijkrichting : geen treffer", !geom::InArc(Me, Left, zero, feet, 3.0f, { -180, 180 }));

    Check("zwaarte : licht, middel, neer", Level(CutS1, 's') == 0 && Level(CutS3, 's') == 1 && Level(CutFall, 's') == 2 && Level(CutS1, 'l') == 1
        && Level(CutJump, 'l') == 2 && Level(RideCut, 's') == 1);

    Check("alleen het Korokblad blaast", Blows("Weapon_Lsword_056") && !Blows("Weapon_Lsword_057") && !Blows("Weapon_Lsword_0560") && !Blows("") && !Blows(nullptr));
    {
        const float me[3] = { 0, 0, 0 }, left[2] = { 1, 0 }, forward[2] = { 0, 1 }, near[3] = { 0, 0, 6 }, far[3] = { 0, 0, 9 }, side[3] = { 5, 0, 1 }, back[3] = { 0, 0, -4 };
        Check("windvlaag : 6 m vooruit wel ; 9 m, opzij en achter niet", geom::InArc(me, left, forward, near, GustReach, GustArc)
            && !geom::InArc(me, left, forward, far, GustReach, GustArc) && !geom::InArc(me, left, forward, side, GustReach, GustArc)
            && !geom::InArc(me, left, forward, back, GustReach, GustArc));
    }
    Check("vuur, ijs en stroom op naam", ElementOf("Weapon_Sword_033") == Fire && ElementOf("Weapon_Lsword_034") == Ice && ElementOf("Weapon_Spear_035") == Shock
        && ElementOf("Weapon_Sword_032") == NoElement && ElementOf("Weapon_Sword_036") == NoElement && ElementOf("Weapon_Bow_033") == NoElement
        && ElementOf("Weapon_Sword_0333") == NoElement && ElementOf("Weapon_Sword_") == NoElement && ElementOf("") == NoElement && ElementOf(nullptr) == NoElement);
    Charge charge;
    int hits = 0;
    for (int i = 0; i < 10; i++)
        hits += charge.Take('s', 10000 + static_cast<std::uint64_t>(i) * 300);
    Check("lading : vier klappen achter elkaar, dan is hij leeg", hits == 4);
    Check("lading komt terug na rust", charge.Take('s', 10900 + 2000 + 900) && !charge.Take('s', 10900 + 2000 + 1200));

    // Aanrijden.
    Check("paard : alleen in volle galop, zoals in het spel", RamPower(Mount::Horse, 11, 11) == 0 && RamPower(Mount::Horse, 13, 13) == 30);
    Check("motor : stapvoets niets, harder is erger", RamPower(Mount::Bike, 5, 5) == 0 && RamPower(Mount::Bike, 10, 10) == 15 && RamPower(Mount::Bike, 20, 20) == 30);
    Check("te voet nooit, en de ander die tegen een stilstaand paard loopt ook niet", RamPower(Mount::None, 30, 30) == 0 && RamPower(Mount::Bike, 0, 9) == 0);
    geom::Pace a, b;
    for (int i = 0; i <= 10; i++) {
        const float t = static_cast<float>(i) * 0.05f, pa[3] = { 0, 0, 15 * t }, pb[3] = { 1, 0, 15 * t + 1 };
        a.Note(pa, 1000 + static_cast<std::uint64_t>(i) * 50);
        b.Note(pb, 1000 + static_cast<std::uint64_t>(i) * 50);
    }
    const float from0[3] = { 0, 0, 0 }, front2[3] = { 0, 0, 2 }, side1[3] = { 1, 0, 1 };
    geom::Pace still;
    Check("snelheid gemeten over een paar beelden", std::fabs(a.Speed() - 15.0f) < 0.1f);
    Check("naast elkaar rijden is geen botsing", RamPower(Mount::Horse, a.Speed(), geom::Closing(a, b, from0, side1)) == 0);
    Check("tegen een stilstaande speler wel", RamPower(Mount::Horse, a.Speed(), geom::Closing(a, still, from0, front2)) == 30);
    const float away[3] = { 0, 0, -2 };
    Check("van hem weg rijden niet", geom::Closing(a, still, from0, away) < 0.0f);
    const float jump[3] = { 500, 0, 500 };
    a.Note(jump, 1700);
    Check("een teleport is geen snelheid", a.Speed() == 0.0f);
    // Trage pc : 15 m/s in het spel, 72 ms per beeld (50 ms speltijd), dus maar 10,4 m/s op de klok.
    geom::Pace slow, clocked;
    for (int i = 0; i <= 12; i++) {
        const float at[3] = { 0, 0, 0.75f * static_cast<float>(i) };
        slow.Note(at, 1000 + static_cast<std::uint64_t>(i) * 72, geom::FrameMaxMs);
        clocked.Note(at, 1000 + static_cast<std::uint64_t>(i) * 72);
    }
    Check("galop op een trage pc telt ook", std::fabs(slow.Speed() - 15.0f) < 0.1f && std::fabs(clocked.Speed() - 10.4f) < 0.2f
        && RamPower(Mount::Horse, slow.Speed(), geom::Closing(slow, still, from0, front2)) == 30);
    const float nose[3] = { 100.5f, 48.6f, 201.8f }, beside[3] = { 101.6f, 48.6f, 200.5f }, back[3] = { 100, 48.6f, 199 };
    Check("alleen voor de neus", geom::InFront(Me, Left, North, nose, FrontLength(Mount::Horse)) && !geom::InFront(Me, Left, North, beside, 1.6f)
        && !geom::InFront(Me, Left, North, back, 1.6f));

    std::printf("%s\n", s_Failed == 0 ? "alles goed" : "FOUTEN");
    return s_Failed != 0;
}
