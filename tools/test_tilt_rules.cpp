/* Kantelpuzzels zonder bewegingssensor (tilt_rules.hpp) : zig c++ -std=c++23 -O1 -I plugin/overlay/source/program tools/test_tilt_rules.cpp */
#include "tilt_rules.hpp"
#include "mouse_moves_rules.hpp"
#include "icon_words.hpp"

#include <cmath>
#include <cstdio>
#include <string>

using namespace coop::tilt;
using coop::mouse::Rotation;
using coop::mouse::Times;

static int s_Bad = 0;
static void Check(bool ok, const char* what) {
    if (!ok) s_Bad++;
    std::printf("%s %s\n", ok ? "goed" : "FOUT", what);
}
static bool Near(float a, float b, float d = 0.01f) { return std::fabs(a - b) <= d; }
static float Far(const Matrix& a, const Matrix& b) {
    float most = 0;
    for (int i = 0; i < 9; i++) most = std::fmax(most, std::fabs(a.m[i] - b.m[i]));
    return most;
}
static Matrix Back(const Matrix& a) {
    Matrix r;
    for (int i = 0; i < 9; i++) r.m[i] = a.m[i % 3 * 3 + i / 3];
    return r;
}
static coop::icon_rules::Set Line(const char* text, bool pad = false) {
    coop::icon_rules::State s;
    Check(coop::icon_rules::ParseLine(text, text + std::strlen(text), s), "regel van de launcher gelezen");
    return pad ? s.m_Pad : s.m_Keys;
}

int main() {
    {
        Stick s;
        Lean l;
        for (int i = 0; i < 30; i++) l = s.Step(1 / 30.0f, 1, 0, Kind::Board);
        Check(Near(l.m_Right, 40, 0.1f) && l.m_Forward == 0, "toets een seconde vast : 40 graden, rustig");
        for (int i = 0; i < 300; i++) l = s.Step(1 / 30.0f, 1, 0, Kind::Board);
        Check(Near(l.m_Right, Stick::MostBoard), "nooit verder dan de grens");
        for (int i = 0; i < 30; i++) l = s.Step(1 / 30.0f, 0, 0, Kind::Board);
        Check(Near(l.m_Right, 10, 0.1f), "los : rustig terug");
        for (int i = 0; i < 10; i++) l = s.Step(1 / 30.0f, 0, 0, Kind::Board);
        Check(Still(l), "en dan precies recht, dus het spel zelf weer");
        Stick a, b;
        Lean x, y;
        for (int i = 0; i < 60; i++) x = a.Step(1 / 60.0f, 0, 1, Kind::Board);
        for (int i = 0; i < 15; i++) y = b.Step(1 / 15.0f, 0, 1, Kind::Board);
        Check(Near(x.m_Forward, y.m_Forward, 0.1f), "even snel bij 15 en 60 beelden per seconde");
        Stick h;
        for (int i = 0; i < 300; i++) l = h.Step(1 / 30.0f, 0.575f, 0, Kind::Board);
        Check(Near(l.m_Right, 22.5f, 0.2f), "halve stick : een kwart, om precies te werken");
        Stick d;
        for (int i = 0; i < 300; i++) l = d.Step(1 / 30.0f, 0.15f, 0.1f, Kind::Board);
        Check(Still(l), "een stick die een beetje scheef staat doet niets");
        for (int i = 0; i < 300; i++) l = d.Step(1 / 30.0f, 0.7071f, 0.7071f, Kind::Board);
        Check(Near(coop::mouse::Length(l.m_Right, l.m_Forward), Stick::MostBoard, 0.2f) && Near(l.m_Right, l.m_Forward), "schuin : samen niet verder dan recht");
        Stick j;
        Check(j.Step(9, 1, 0, Kind::Board).m_Right <= 4.01f, "na een hapering geen sprong");
        Stick c;
        for (int i = 0; i < 30; i++) l = c.Step(1 / 30.0f, 1, 0, Kind::Club);
        Check(Near(l.m_Right, Stick::MostSwing), "club : helemaal uitgehaald");
        for (int i = 0; i < 20; i++) l = c.Step(1 / 30.0f, -1, 0, Kind::Club);
        Check(Near(l.m_Right, -Stick::MostSwing), "en binnen 0,7 s de hele zwaai de andere kant op");
        c.Reset();
        Check(Still(c.Step(0, 0, 0, Kind::Club)), "opnieuw vastpakken begint recht");
    }
    {
        /* Zoals 0x634490 rekent : het verschil met grip, van Link naar de wereld, op de stand van het blad. Camera kijkt naar -z, zoals bij de
           borden in 013. */
        const auto put = [](const Lean& l, const Matrix& grip, const Matrix& real) { return Times(Back(grip), SensorWith(l, 0, -1, {}, {}, grip, real)); };
        const float held[3] = { 0.3f, 1.1f, -0.4f }, moved[3] = { 0.2f, 0, 0 };
        const Matrix grip = Rotation(held), real = Times(grip, Rotation(moved));
        Check(Far(put({}, grip, grip), {}) < 0.001f, "geen sensor en geen stick : het blad blijft recht");
        Check(Far(put({}, grip, real), Rotation(moved)) < 0.001f, "sensor en geen stick : precies de sensor");
        const Matrix r = put({ 30, 0, 0 }, grip, grip), f = put({ 0, 30, 0 }, grip, grip);
        Check(Near(r.m[3], -0.5f, 0.001f), "stick naar rechts : rechterkant 30 graden omlaag");
        Check(Near(-f.m[5], -0.5f, 0.001f), "stick naar voren : verre kant omlaag");
        Check(Far(put({ 30, 0, 0 }, grip, real), Times(r, Rotation(moved))) < 0.001f, "stick bovenop de sensor");
        const Matrix club = put(Toward({ -30, 0, 0 }, Kind::Club), grip, grip), hammer = put(Toward({ -30, 0, 0 }, Kind::Hammer), grip, grip);
        Check(-club.m[1] < -0.49f, "club : de kop (onder) gaat naar links bij stick naar links, naar de bal in 013");
        Check(hammer.m[1] < -0.49f, "hamer : de kop (boven) ook");
        const Matrix far = put(Toward({ 0, -30, 0 }, Kind::Club), grip, grip);
        Check(-far.m[7] > 0.49f, "club : stick naar achteren, de kop komt naar je toe");
    }
    {
        Matrix zero;
        for (float& v : zero.m) v = 0;
        Matrix bad;
        bad.m[1] = NAN;
        Check(IsRotation({}) && !IsRotation(zero) && !IsRotation(bad), "nullen en onzin zijn geen stand");
        const float g[3] = { 0, 0, 0 }, one[3] = { 0.1f, -0.99f, 0 };
        using State = SensorWatch::State;
        SensorWatch w;
        Check(w.Now(5000) == State::Unknown, "nog niets gelezen : onbekend, dus niets zeggen");
        for (int t = 1000; t < 2900; t += 33) w.Read(t, g);
        Check(w.Now(2900) == State::Unknown, "eerst even kijken");
        for (int t = 2900; t < 3200; t += 33) w.Read(t, g);
        Check(w.Now(3200) == State::Missing, "alleen nullen : er is geen sensor");
        w.Read(3300, one);
        Check(w.Now(3301) == State::Works, "zwaartekracht gemeten : er is er wel een");
        for (int t = 3333; t < 4200; t += 33) w.Read(t, g);
        Check(w.Now(4200) == State::Works, "een tweede controller zonder sensor verandert dat niet");
        for (int t = 4200; t < 4600; t += 33) w.Read(t, g);
        Check(w.Now(4600) == State::Missing, "sensor weg : binnen een seconde gezien");
        Check(w.Now(9000) == State::Unknown, "wordt er niets meer gelezen, dan onbekend");
    }
    {
        using Say = Hint::Say;
        Hint h;
        Check(h.Step(1000, false, -1, true) == Say::Nothing && h.Step(1100, false, 12, true) == Say::Nothing, "ver weg : niets");
        Check(h.Step(1200, false, 4, true) == Say::Near && h.Step(1300, false, 4, true) == Say::Nothing, "naast het bord zonder sensor : een keer");
        Check(h.Step(1400, false, 12, true) == Say::Nothing && h.Step(1500, false, 4, true) == Say::Nothing, "even weglopen : niet opnieuw");
        Check(h.Step(2000, true, 1, true) == Say::Held && h.Step(2100, true, 1, true) == Say::Nothing, "vastgepakt : een keer");
        h.Step(3000, false, 1, true);
        Check(h.Step(4000, true, 1, true) == Say::Nothing, "telkens loslaten en pakken : niet telkens");
        h.Step(5000, false, 1, true);
        Check(h.Step(90000, true, 1, true) == Say::Held, "na een minuut weer wel");
        h.Step(91000, false, 40, true);
        Check(h.Step(92000, false, 4, true) == Say::Near, "nieuw bord of later terug : weer wel");
        Hint s;
        Check(s.Step(1000, false, 2, false) == Say::Nothing && s.Step(1100, true, 1, false) == Say::Held, "met sensor : pas bij het vastpakken");
    }
    {
        const coop::icon_rules::Set none;
        const auto wasd = Line("I kb LS=k-WASD LSu=k-W LSl=k-A LSd=k-S LSr=k-D RS=m-@mouse"), arrows = Line("I kb LS=k-@arrows RS=m-@mouse"),
            odd = Line("I kb LSu=k-@space LSl=k-@shift LSd=k-F LSr=k-@tab RS=m-@mouse"), pad = Line("I pad A=rrB LS=r-L", true);
        const auto say = [](const char* text, const coop::icon_rules::Set& set, bool english) {
            char out[256];
            coop::icon_words::Fill(text, set, english, out, sizeof(out));
            return std::string(out);
        };
        Check(say(Text(Hint::Say::Held, Kind::Board, false, false), none, false) == "Kantel het blad met de linkerstick", "controller : de linkerstick");
        Check(say(Text(Hint::Say::Held, Kind::Board, true, false), wasd, false) == "Kantel het blad met WASD of de muis", "toetsenbord : de ingestelde toetsen en de muis");
        Check(say(Text(Hint::Say::Near, Kind::Board, true, true), arrows, true) == "No motion sensor? Use the arrow keys", "pijltjes, in het Engels");
        Check(say("{LS}", odd, false) == "Spatie, Shift, F, Tab" || say("{LS}", odd, false) == "spatie, Shift, F, Tab", "losse lange toetsen : alle vier genoemd");
        bool fits = true, brief = true;
        for (const bool english : { false, true })
            for (const Kind kind : { Kind::Board, Kind::Club, Kind::Hammer })
                for (const auto* set : { &none, &wasd, &arrows, &pad }) {
                    const bool mouse = set == &wasd || set == &arrows;
                    for (const auto how : { Hint::Say::Near, Hint::Say::Held })
                        fits &= coop::mouse::Letters(say(Text(how, kind, mouse, english), *set, english).c_str()) <= 46;
                    brief &= coop::mouse::Letters(say(Short(kind, english), *set, english).c_str()) <= 24;
                }
        Check(fits, "elke uitleg past in de banner (46 tekens)");
        Check(brief, "en de korte onder de minimap (24 tekens)");
        Check(IsPuzzle("DungeonRotateTagGyroHammer") && !IsPuzzle("DungeonRotateTag") && KindOf("DungeonRotateTagGyroPutter") == Kind::Club
            && KindOf("DungeonRotateTagGyroHammer") == Kind::Hammer && KindOf("DungeonRotateTagGyro") == Kind::Board, "de hamer van 040 doet mee");
    }
    std::printf("%s\n", s_Bad == 0 ? "ALLES GOED" : "NIET ALLES GOED");
    return s_Bad != 0;
}
