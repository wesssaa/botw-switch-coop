// zig c++ -std=c++23 tools/test_mouse_rules.cpp ; elke regel "ok" of "FOUT".
#include "../plugin/overlay/source/program/mouse_menu_rules.hpp"
#include "../plugin/overlay/source/program/mouse_moves_rules.hpp"
#include "../plugin/overlay/source/program/mouse_rules.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace coop::mouse;

static int s_Bad = 0;
static void Check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok" : "FOUT", what);
    s_Bad += !ok;
}

struct Game {
    Player m_Player;
    Tuning m_T;
    std::uint64_t m_Now = 5000;
    int m_Frame = 33;
    bool m_Filled = true, m_Menu = false;
    Result m_Last;
    int m_Places = 0;            // plekken verder in de balk
    int m_Selected = 0;          // hoe vaak de balk dichtging
    std::uint64_t m_Cross = 0;
    int m_Side = 0;
    float m_Turned = 0.0f;       // ms op volle uitslag, zoals het spel het ziet
    bool m_CameraInBar = false;

    Result Step(std::uint64_t held = 0, int dx = 0, int dy = 0, int wheel = 0) {
        m_Now += m_Frame;
        m_Last = m_Player.Step(m_Now, static_cast<float>(m_Frame), held, dx, dy, wheel, m_Menu, m_Filled, m_T);
        const std::uint64_t cross = (held | m_Last.m_Buttons) & CrossBars;
        const int side = m_Last.m_X >= 0.5f ? 1 : m_Last.m_X <= -0.5f ? -1 : 0;
        if (cross != 0) {
            if (side != 0 && side != m_Side)
                m_Places += side;
            m_CameraInBar |= m_Last.m_Y != 0.0f || (m_Last.m_X != 0.0f && std::fabs(m_Last.m_X) != 1.0f);
        } else {
            const float x = std::fabs(m_Last.m_X) > 0.2f ? (std::fabs(m_Last.m_X) - 0.2f) / 0.8f : 0.0f;
            m_Turned += (m_Last.m_X < 0 ? -x : x) * static_cast<float>(m_Frame);
        }
        if (m_Cross != 0 && cross == 0)
            m_Selected++;
        m_Cross = cross;
        m_Side = side;
        return m_Last;
    }
    void Run(int ms, std::uint64_t held = 0) { for (int t = 0; t < ms; t += m_Frame) Step(held); }
};

int main() {
    for (int frame : { 10, 16, 33, 50 }) {
        char text[96];
        Game g; g.m_Frame = frame;
        for (int i = 0; i < 20; i++) g.Step(0, 20);
        g.Run(400);
        std::snprintf(text, sizeof(text), "camera draait zo ver als de muis ging (beeld %d ms) : %.1f", frame, g.m_Turned);
        Check(std::fabs(g.m_Turned - 100.0f) < 1.5f, text);
        Check(g.m_Last.m_X == 0.0f && !g.m_Last.m_Stick, "en staat daarna stil, de stick is vrij");
    }
    {
        Game g; g.Step(0, 1);
        Check(g.m_Last.m_X > 0.2f, "een klein tikje komt boven de dode zone uit");
        g.Run(300);
        Check(std::fabs(g.m_Turned - 0.25f) < 0.05f, "en draait precies dat kleine beetje");
    }
    {
        Game g; g.Step(0, 100000);
        Check(g.m_Last.m_X <= 1.0001f, "nooit verder dan de volle uitslag");
        g.m_Turned = 0; g.Run(1000);
        Check(g.m_Turned < 230.0f, "een enorme ruk draait hooguit kort na");
    }
    {
        Game g; g.Step(0, 30, 40);
        Check(g.m_Last.m_X > 0 && g.m_Last.m_Y < 0, "muis omlaag : camera omlaag");
        Check(std::fabs(g.m_Last.m_Y / g.m_Last.m_X + 4.0f / 3.0f) < 0.01f, "schuin blijft schuin");
        Game h; h.m_T.m_Invert = true; h.Step(0, 0, 40);
        Check(h.m_Last.m_Y > 0, "omkeren draait op en neer om");
        Game a, b; a.Step(0, 8); a.Run(400); b.Step(ButtonZR, 8); b.Run(400, ButtonZR);
        Check(std::fabs(b.m_Turned / a.m_Turned - 0.65f) < 0.02f, "met de boog 65 procent zo snel");
        Game s; s.m_T.m_Speed = 200; s.Step(0, 8); s.Run(400);
        Check(std::fabs(s.m_Turned / a.m_Turned - 2.0f) < 0.05f, "snelheid 200 is twee keer zo ver");
    }
    for (int n : { 1, 2, 5, -1, -3 }) {
        char text[96];
        Game g; g.Step(0, 0, 0, n);
        Check(g.m_Cross == CrossRight, "scrollen : kruis rechts (wapens)");
        g.Run(4000);
        std::snprintf(text, sizeof(text), "wiel %d : precies %d plek(ken), balk een keer dicht", n, g.m_Places);
        Check(g.m_Places == n && g.m_Selected == 1, text);
    }
    {
        Game g;
        for (int i = 0; i < 4; i++) { g.Step(0, 0, 0, 1); g.Run(350); }
        Check(g.m_Selected == 0, "tikken met rust ertussen : de balk blijft open");
        g.Run(200);
        Check(g.m_Selected == 0, "ruim 0,5 s na de laatste tik nog open");
        g.Run(400);
        Check(g.m_Selected == 1 && g.m_Places == 4, "daarna vanzelf gekozen, vier plekken verder");
    }
    {
        Game g; g.Step(ButtonZR, 0, 0, 1);
        Check(g.m_Cross == CrossLeft, "met de boog gericht : kruis links (pijlen)");
        g.Run(3000, ButtonZR);
        Check(g.m_Places == 1 && g.m_Selected == 1, "een pijl verder");
        g.Step(ButtonZR | CrossRight); g.Run(300, ButtonZR | CrossRight);
        Check(g.m_Cross == CrossRight && g.m_Last.m_Stick, "3 met de boog : kruis rechts (bogen)");
    }
    for (auto cross : { CrossLeft, CrossUp, CrossRight }) {
        Game g; g.Run(400, cross);
        g.Step(cross, 0, 0, 2); g.Run(600, cross);
        Check(g.m_Places == 2 && g.m_Selected == 0, "cijfer ingedrukt : wiel schuift twee plekken, blijft open");
        g.Step(cross, 95, 60); g.Run(400, cross);
        Check(g.m_Places == 3, "muis opzij schuift een plek");
        g.Step(cross, -190); g.Run(600, cross);
        Check(g.m_Places == 1, "muis terug schuift terug");
        g.Step(0); g.Run(100);
        Check(g.m_Selected == 1 && !g.m_CameraInBar, "loslaten kiest meteen ; de camera stond al die tijd stil");
        g.Run(200); g.m_Turned = 0; g.Step(0, 40); g.Run(300);
        Check(g.m_Turned > 9.0f, "daarna is de camera weer van de muis");
    }
    {
        Game g; g.Run(300, CrossLeft); g.Step(CrossLeft, 0, 0, 3); g.Step(0); 
        Check(g.m_Cross == CrossLeft, "vlug losgelaten : eerst afmaken");
        g.Run(1500);
        Check(g.m_Places == 3 && g.m_Selected == 1, "dan pas kiezen, alle drie geteld");
    }
    {
        Game g; g.Step(CrossUp); g.Step(0); g.Run(200);
        Check(g.m_Selected == 1 && g.m_Places == 0, "alleen even tikken op een cijfer : niets verschoven, meteen dicht");
    }
    {
        Game g; g.m_Filled = false; g.Step(0, 0, 0, 1);
        Check(g.m_Cross == 0 && !g.m_Last.m_Stick, "geen wapens : scrollen doet niets");
        g.Step(CrossLeft, 10); 
        Check(g.m_Last.m_Buttons == 0 && g.m_Last.m_X > 0 && g.m_Last.m_X < 1.0f, "geen schilden : camera blijft gewoon werken");
        g.Step(CrossLeft, 0, 0, 1);
        g.Run(500, CrossLeft);
        Check(!g.m_Last.m_Stick, "en geen tik van de stick");
    }
    {
        Game g; g.m_Menu = true; g.Step(0, 500, 500, 0);
        Check(!g.m_Last.m_Stick, "menu open : de muis draait niets");
        g.Step(0, 0, 0, 1);
        Check(g.m_Last.m_Y == -1.0f && g.m_Last.m_Buttons == 0, "wiel omlaag in een menu : stick omlaag, geen kruis");
        g.Run(400);
        Check(!g.m_Last.m_Stick, "en weer los");
        g.m_Menu = false; g.Step();
        Check(!g.m_Last.m_Stick, "menu dicht : geen naloop");
        g.Step(0, 0, 0, 1); g.m_Menu = true; g.Run(2500);
        Check(g.m_Places == 1 && g.m_Selected == 1, "een balk die het spel als menu meldt gaat gewoon door");
    }
    {
        Game g; g.Step(CrossLeft | CrossRight); 
        Check(g.m_Last.m_Buttons == 0, "twee richtingen tegelijk : geen balk");
        g.Step(CrossLeft); g.Run(100, CrossLeft); g.Step(CrossUp);
        Check(g.m_Last.m_Buttons == CrossUp, "van 1 naar 2 : de andere balk");
    }
    {
        Sample s;
        const auto parse = [&](const char* t) { return ParseLine(t, t + std::strlen(t), s); };
        Check(parse("M 4294967290 12 3 208 1 120 50 20 180 1") && s.m_X == 4294967290u && s.m_Wheel == 3 && s.m_Buttons == 0x208 && s.m_Grabbed
            && s.m_Tuning.m_Speed == 120 && s.m_Tuning.m_Invert, "regel van de launcher gelezen");
        Check(parse("M 0 0 0 ffffffff 0 100 50 20 180 0") && s.m_Buttons == 0xffff, "alleen de 16 gewone knoppen");
        for (const char* bad : { "", "M", "M 1 2 3", "X 0 0 0 0 0 100 50 20 180 0", "M 0 0 0 0 2 100 50 20 180 0", "M 0 0 0 0 0 0 50 20 180 0",
                "M -1 0 0 0 0 100 50 20 180 0", "M 0 0 0 0 0 100 50 20 180 0 9", "M 0 0 0 0 0 100 50 20 180 ", "M 0  0 0 0 100 50 20 180 0" })
            Check(!parse(bad), "kapotte regel geweigerd");
        Check(StickBits(1, 0) == StickRRight && StickBits(-1, 0) == StickRLeft && StickBits(0, 1) == StickRUp && StickBits(0, -1) == StickRDown
            && StickBits(0.3f, 0.3f) == 0, "richtingsbits van de stick");
    }
    {
        /* Zoals het spel rekent : stick x snelheid, en bij de volgcamera op en neer het kwadraat. Altijd dezelfde hoek. */
        const Tuning t;
        for (int frame : { 16, 33, 50, 100, 150 })
            for (int ms : { 150, 700 }) {
                float side = 0.0f, tilt = 0.0f, lin = 0.0f;
                int left = 1500;
                const int steps = ms / frame > 0 ? ms / frame : 1;
                for (int i = 0; i < steps; i++) {
                    const int d = i == steps - 1 ? left : 1500 / steps;
                    left -= d;
                    const auto turn = TurnOf(d, -d, false, t);
                    const float len = static_cast<float>(frame) / 33.333f, speed = 2.1f * 1.3f * len;
                    side += LinearStick(turn.m_Right, speed) * speed;
                    lin += LinearStick(turn.m_Up, speed) * speed;
                    const float y = SquareStick(-turn.m_Up / 90.0f, speed);
                    tilt += (y > 0 ? y * y : -y * y) / SquareDivisor * speed * 90.0f;
                }
                char text[96];
                std::snprintf(text, sizeof(text), "1500 tellen in %d ms, beeld %d ms : %.1f graden opzij, %.2f omhoog", ms, frame, side, tilt);
                Check(std::fabs(side - 75.0f) < 0.1f && std::fabs(tilt - 75.0f) < 0.1f && std::fabs(lin - tilt) < 0.1f, text);
            }
        Check(std::fabs(TurnOf(1500, 0, true, t).m_Right - 48.75f) < 0.01f, "met de boog 65 procent");
        Check(TurnOf(0, 10, false, t).m_Up < 0 && TurnOf(0, 10, false, { .m_Invert = true }).m_Up > 0, "muis omlaag kijkt omlaag, omkeren draait het om");
        Check(TiltAfter(10, 50, -20, 60) == -20 && TiltAfter(10, -80, -20, 60) == 60 && TiltAfter(10, 5, -20, 60) == 5, "op en neer binnen de grenzen van het spel");
        Check(LinearStick(10, 0) == 0 && SquareStick(1, 0) == 0 && SquareStick(0, 1) == 0, "nooit delen door nul");
        Check(HoldStick * HoldStick / SquareDivisor * 6.0f * 180.0f < 0.0001f, "vasthouden draait zelf niets");
        Game g; g.Step(0, 40);
        Check(g.m_Last.m_Camera && std::fabs(g.m_Last.m_Turn.m_Right - 2.0f) < 0.001f, "een beeld : 40 tellen is 2 graden");
        g.Step();
        Check(g.m_Last.m_Camera && g.m_Last.m_Turn.m_Right == 0.0f, "daarna niets meer, geen naloop");
        g.Step(CrossUp, 40);
        Check(!g.m_Last.m_Camera && g.m_Last.m_Turn.m_Right == 0.0f, "keuzebalk open : geen graden");
        Game h; h.m_Menu = true; h.Step(0, 40);
        Check(!h.m_Last.m_Camera && h.m_Last.m_Turn.m_Right == 0.0f, "menu open : geen graden");
    }
    {
        /* Nagedaan : DungeonRotateGyro::calc_. Verschil met het vastpakken -> as en hoek -> van Link naar de wereld -> op het blad. */
        const auto board = [](const Matrix& sensor, const Matrix& grip, const Matrix& link, const Matrix& actor) {
            Matrix back;
            for (int i = 0; i < 9; i++) back.m[i] = grip.m[i % 3 * 3 + i / 3];
            const Matrix d = Times(back, sensor);
            const double angle = std::acos(std::fmax(-1.0, std::fmin(1.0, (d.m[0] + d.m[4] + d.m[8] - 1.0) / 2.0))), s = 2.0 * std::sin(angle);
            float v[3] = {};
            if (s > 1e-6) {
                const double a[3] = { (d.m[7] - d.m[5]) / s * angle, (d.m[2] - d.m[6]) / s * angle, (d.m[3] - d.m[1]) / s * angle };
                for (int i = 0; i < 3; i++) v[i] = static_cast<float>(link.m[i * 3] * a[0] + link.m[i * 3 + 1] * a[1] + link.m[i * 3 + 2] * a[2]);
            }
            Matrix level;
            for (int i = 0; i < 9; i++) level.m[i] = actor.m[i % 3 * 3 + i / 3];
            return Times(Times(actor, Rotation(v)), level);   /* hoe het blad staat ten opzichte van recht */
        };
        const float turn[3] = { 0.3f, 1.1f, -0.4f }, yaw[3] = { 0, 2.0f, 0 };
        bool right = true, forward = true, spin = true, level = true;
        for (float a = 0; a < 6.2f; a += 0.7f)
            for (float b = 0; b < 6.2f; b += 0.9f) {
                const float fx = std::sin(a), fz = std::cos(a), lx = std::sin(b), lz = std::cos(b);
                const Matrix link { { lz, 0, lx, 0, 1, 0, -lx, 0, lz } }, grip = Rotation(turn), actor = Rotation(yaw);
                const auto at = [&](Lean l) { return board(SensorFor(l, fx, fz, actor, link, grip), grip, link, actor); };
                const auto y = [](const Matrix& m, float x, float z) { return m.m[3] * x + m.m[5] * z; };   /* hoogte van een punt op het blad */
                const Matrix r = at({ 30, 0, 0 }), f = at({ 0, 30, 0 }), s = at({ 0, 0, 90 }), n = at({});
                right &= std::fabs(y(r, -fz, fx) + 0.5f) < 0.001f && std::fabs(y(r, fx, fz)) < 0.001f;
                forward &= std::fabs(y(f, fx, fz) + 0.5f) < 0.001f && std::fabs(y(f, -fz, fx)) < 0.001f;
                spin &= std::fabs(s.m[0] * fx + s.m[2] * fz + fz) < 0.001f && std::fabs(s.m[6] * fx + s.m[8] * fz - fx) < 0.001f;
                for (int i = 0; i < 9; i++) level &= std::fabs(n.m[i] - Matrix {}.m[i]) < 0.001f;
            }
        Check(right, "kantelen : muis naar rechts, de rechterkant 30 graden omlaag, hoe Link en het blad ook staan");
        Check(forward, "muis naar voren : de verre kant omlaag");
        Check(spin, "wiel : het blad draait plat rechtsom");
        Check(level, "niets gedaan : het blad staat recht");
        const Matrix far = board(SensorFor({ 170, 170, 0 }, 0, 1, {}, {}, {}), {}, {}, {});
        Check(std::fabs((far.m[0] + far.m[4] + far.m[8] - 1) / 2 - std::cos(170 * 0.01745329f)) < 0.01f, "samen nooit verder dan 170 graden");
    }
    {
        Sample s;
        const auto parse = [&](const char* t) { return ParseLine(t, t + std::strlen(t), s); };
        Check(parse("M 0 0 0 10201 1 100 65 20 180 0") && s.m_Bow && !s.m_Whistle && s.m_Buttons == 0x201, "0x10000 : bogen kiezen, nooit als knop door");
        Check(parse("M 0 0 0 20000 1 100 65 20 180 0") && !s.m_Bow && s.m_Whistle && s.m_Buttons == 0, "0x20000 : whistle sprinten, nooit als knop door");
        Check(parse("M 0 0 0 0 1 100 65 20 180 0") && !s.m_Bow && !s.m_Whistle, "los : allebei weer uit");
        const Sample before = s;
        Check(!parse("K C V") && !parse("Z iets nieuws 1 2 3") && s == before, "regel K of een onbekende regel : M blijft zoals hij was");
        Keys k;
        const auto keys = [&](const char* t) { return ParseKeys(t, t + std::strlen(t), k); };
        const auto are = [&](const char* y, const char* n) { return std::strcmp(k.m_Yes, y) == 0 && std::strcmp(k.m_No, n) == 0; };
        Check(keys("K C V") && are("C", "V"), "regel K gelezen");
        Check(keys("K Muis_4 -") && are("Muis 4", ""), "liggend streepje is een spatie, - is geen toets");
        Check(keys("K _ 123456789012") && are("_", "123456789012"), "twaalf tekens mag");
        const Keys was = k;
        for (const char* bad : { "", "K", "K ", "K C", "K C ", "K  V", "K C V X", "K C V ", "K 1234567890123 V", "K C 1234567890123", "K C \x01", "K \xc3\xa9 V", "M C V", "k C V" })
            Check(!keys(bad) && k == was, "kapotte regel K geweigerd, de oude toetsen blijven");
        Rhythm r;
        const char* fine = "R 1 2 0";
        Check(ParseRhythm(fine, fine + 7, r) && r.m_On == 1 && r.m_Off == 2 && !r.m_Whistle, "regel R gelezen");
        for (const char* bad : { "R 0 0 1", "R 1 2", "R 1 2 3", "R 10 2 1", "K 1 2 0" })
            Check(!ParseRhythm(bad, bad + std::strlen(bad), r), "kapotte regel R geweigerd");
    }
    {
        BowPick p;
        int places = 0;
        for (int i = 0; i < 5; i++) places += p.Step(true, i % 2, 0);
        Check(places == 2, "bogen : een tik van het wiel is een plek");
        Check(p.Step(true, 0, 80) == 0 && p.Step(true, 0, 15) == 1 && p.Step(true, 0, -100) == -1, "muis opzij : elke 90 tellen een plek");
        p.Step(false, 3, 500);
        Check(p.Step(false, 3, 500) == 0 && p.Step(true, 0, 10) == 0, "zonder de toets niets, en geen rest van daarvoor");
        Check(NextBow(0, 4, 1) == 1 && NextBow(3, 4, 1) == 0 && NextBow(0, 4, -1) == 3 && NextBow(1, 4, -6) == 3, "rond, vooruit en terug");
        Check(NextBow(-1, 4, 1) == 0 && NextBow(-1, 4, -1) == 3, "geen boog om : de eerste of de laatste");
        Check(NextBow(0, 1, 1) == 0 && NextBow(-1, 0, 1) == -1 && NextBow(2, 4, 0) == 2, "een boog, geen boog of geen tik : niets");
    }
    {
        const auto play = [](int on, int off, int frames) {
            WhistleRun w; char line[64] = {};
            for (int i = 0; i < frames; i++) line[i] = w.Step(true, Footing::Yes, { on, off, true }).m_B ? 'B' : '.';
            static char s_Line[64]; std::memcpy(s_Line, line, sizeof(line)); return s_Line;
        };
        Check(std::strcmp(play(1, 1, 8), "..B.B.B.") == 0, "ritme 1 om 1 : eerst fluiten, dan om het beeld B");
        Check(std::strcmp(play(1, 2, 9), "..B..B..B") == 0, "ritme 1 om 2");
        Check(std::strcmp(play(1, 0, 6), "..BBBB") == 0 && std::strcmp(play(0, 1, 6), "......") == 0, "B vast, of nooit B : om mee te vergelijken");
        WhistleRun w;
        for (int i = 0; i < 3; i++) w.Step(true, Footing::Yes, {});
        const auto off = w.Step(false, Footing::Yes, {});
        Check(!off.m_Active && !off.m_B && !off.m_Whistle, "losgelaten : in hetzelfde beeld alles los");
        Check(!w.Step(true, Footing::Yes, {}).m_B, "daarna begint het opnieuw met fluiten");
        for (int i = 0; i < 4; i++) w.Step(true, Footing::Yes, {});
        const auto air = w.Step(true, Footing::Brief, {});
        Check(air.m_Active && air.m_Whistle && !air.m_B, "even los van de grond : fluiten blijft, geen B");
        for (int i = 0; i < 6; i++) w.Step(true, Footing::Brief, {});
        Check(!w.Step(true, Footing::Brief, {}).m_Active, "langer in de lucht : klaar");
        Check(!w.Step(true, Footing::No, {}).m_Active, "zwemmen, menu, minigame : niets");
        WhistleRun fresh;
        Check(!fresh.Step(true, Footing::Brief, {}).m_Active, "in de lucht begint het niet");
    }
    {
        const Keys c { "C", "V" }, longest { "MuisknopVier", "MuisknopVijf" };
        char t[96];
        const auto is = [&](const char* want) { const bool ok = std::strcmp(t, want) == 0; if (!ok) std::printf("   \"%s\"\n", t); return ok; };
        Check(KeyText(t, sizeof(t), 46, Ask::YesNo, c, false) && is("Houd C ingedrukt = ja, V = nee"), "ja en nee");
        Check(KeyText(t, sizeof(t), 46, Ask::YesNo, c, true) && is("Hold C = yes, V = no"), "yes and no");
        Check(KeyText(t, sizeof(t), 46, Ask::YesNo, longest, false) && is("Houd MuisknopVier = ja, MuisknopVijf = nee"), "lange namen : de korte zin");
        struct { Ask m_Ask; int m_Max; } boxes[] = { { Ask::YesNo, 46 }, { Ask::YesNo, 60 }, { Ask::Again, 46 }, { Ask::Join, 46 }, { Ask::OnlyYes, 24 } };
        for (const auto& b : boxes)
            for (bool en : { false, true }) {
                KeyText(t, sizeof(t), b.m_Max, b.m_Ask, longest, en);
                Check(Letters(t) <= b.m_Max && std::strstr(t, "…") == nullptr && std::strstr(t, "MuisknopVier") != nullptr, t);
            }
        for (const char* q : { "Oude co-op-wereld?", "Een heel lange naam roept jou", "Hyrule-race?" })
            for (Ask a : { Ask::OldWorld, Ask::Tail })
                for (bool en : { false, true }) {
                    KeyQuestion(t, sizeof(t), 64, q, a, longest, en);
                    Check(Letters(t) <= 64 && std::strstr(t, "MuisknopVijf: n") != nullptr, t);
                }
        KeyQuestion(t, sizeof(t), 64, "Link roept jou", Ask::Tail, c, false);
        Check(is("Link roept jou \xc2\xb7 Houd C: ja \xc2\xb7 V: nee"), "vraag in het pauzemenu");
        const Keys onlyYes { "C", "" }, none {};
        std::strcpy(t, "blijft");
        Check(!KeyText(t, sizeof(t), 46, Ask::YesNo, onlyYes, false) && !KeyText(t, sizeof(t), 46, Ask::Join, none, false)
            && !KeyQuestion(t, sizeof(t), 64, "x", Ask::Tail, onlyYes, false) && is("blijft"), "toets onbekend : de tekst van de controller blijft");
        Check(KeyText(t, sizeof(t), 46, Ask::Join, onlyYes, false) && is("Mee? Houd C ingedrukt"), "alleen ja nodig");
    }
    {
        Sample s;
        const char* line = "M 0 0 0 40008 1 100 65 20 180 0";
        Check(ParseLine(line, line + std::strlen(line), s) && s.m_Mouse == MouseLeft && s.m_Buttons == 8 && !s.m_Bow, "muisknop zelf apart, nooit als knop door");
        constexpr std::uint32_t Y = 8, ZR = 1u << 9, A = 1, B = 2, L = 1u << 6, R = 1u << 7;
        const auto menu = Screen::Menu, play = Screen::None;
        for (bool real : { true, false }) {
            const std::uint32_t left = real ? MouseLeft : 0, right = real ? MouseRight : 0;
            Clicks c; std::uint64_t now = 1000;
            const auto step = [&](Screen at, std::uint32_t b, std::uint32_t m) { now += 33; return c.Step(now, at, b, m); };
            Check(step(play, Y, left) == Y && step(play, ZR, right) == ZR, real ? "spelen : slaan en richten zoals altijd" : "oude launcher : idem");
            step(play, 0, 0);
            Check(step(menu, Y, left) == A && step(menu, 0, 0) == 0 && step(menu, ZR, right) == B, "menu : links A, rechts B");
            Check(step(play, ZR, right) == 0 && step(play, ZR, right) == 0, "menu dicht met rechts nog vast : geen boog");
            step(play, 0, 0);
            Check(step(play, Y, left) == 0, "meteen daarna klikken : geen slag");
            for (int i = 0; i < 30; i++) step(play, Y, left);
            Check(step(play, Y, left) == 0, "ook niet als hij blijft vasthouden");
            step(play, 0, 0);
            Check(step(play, Y, left) == Y, "losgelaten en opnieuw : weer slaan");
            step(play, 0, 0); step(play, ZR, right);
            Check(step(menu, ZR, right) == ZR && step(play, ZR, right) == ZR, "richtend het menu in en uit : de knop blijft gewoon vast");
        }
        Clicks c;
        Check(c.Step(100, menu, 1u << 8, MouseBack) == L && c.Step(130, menu, L, MouseForward) == R, "zijknoppen : L en R");
        c.Step(160, menu, 0, 0);
        Check(c.Step(200, menu, 1u << 5, MouseMiddle) == 1u << 5 && c.Step(230, play, 1u << 5, MouseMiddle) == 0, "midden houdt in een menu zijn knop, en valt weg als het dichtgaat");
        c.Step(260, menu, 0, 0); c.Step(300, menu, Y, 0);
        Check(c.Step(330, menu, Y | A, 0) == (Y | A) && c.Step(360, menu, Y | ZR, MouseRight) == (Y | B), "toetsen blijven werken, ook tijdens een klik");
        Clicks own;   /* zelf ingesteld : links is A, rechts is slaan */
        Check(own.Step(100, play, A, MouseLeft) == A && own.Step(130, menu, Y, MouseRight) == B, "eigen indeling : in een menu toch links A, rechts B");
    }
    {
        ScreenWatch w;
        Check(w.Step(1000, true, false, false, false) == Screen::Menu && w.Step(1033, true, true, false, false) == Screen::Map
            && w.Step(1066, false, false, true, false) == Screen::Talk && w.Step(1100, false, false, false, false) == Screen::None, "menu, kaart, gesprek en spelen");
        w.Step(2000, false, false, false, true);
        Check(w.Step(2033, true, false, false, true) == Screen::None && w.Step(2066, true, false, false, false) == Screen::None, "de snelle keuzebalk is geen menu");
        w.Step(2100, false, false, false, false);
        Check(w.Step(2800, true, false, false, false) == Screen::Menu, "daarna een echt menu wel");
    }
    for (int frame : { 16, 33, 66 }) {
        /* Zoals het spel het ziet : een vak per keer dat de stick opzij gaat. */
        struct Grid { Slide m_S; std::uint64_t m_Now = 5000; int m_X = 0, m_Y = 0, m_Frame; Slide::Out m_Last;
            void Step(int dx, int dy, int wheel = 0, int speed = 100) {
                m_Now += m_Frame; const auto o = m_S.Step(m_Now, dx, dy, wheel, speed);
                if (o.m_X != 0 && o.m_X != m_Last.m_X) m_X += o.m_X;
                if (o.m_Y != 0 && o.m_Y != m_Last.m_Y) m_Y += o.m_Y;
                m_Last = o; }
            void Rest(int ms) { for (int t = 0; t < ms; t += m_Frame) Step(0, 0); } };
        const auto fresh = [&] { Grid g; g.m_Frame = frame; g.m_S.Open(g.m_Now); return g; };
        Grid g = fresh(); g.Step(2000, 2000); g.Rest(1000);
        Check(g.m_X == 0 && g.m_Y == 0, "net open : het rondkijken schuift niets");
        g.Step(130, 20); g.Rest(1000);
        Check(g.m_X == 1 && g.m_Y == 0, "een vak naar rechts, niet schuin");
        g.Step(10, 130); g.Rest(1000);
        Check(g.m_X == 1 && g.m_Y == -1, "muis omlaag : een vak omlaag");
        g.Step(80, 0); g.Rest(600); g.Step(80, 0); g.Rest(600);
        Check(g.m_X == 1, "twee kleine tikjes met rust ertussen : niets");
        g.Step(-60, 0, 0, 200); g.Rest(1000);
        Check(g.m_X == 0, "snelheid 200 : half zo ver bewegen is genoeg");
        g = fresh(); g.Rest(300); g.Step(5000, 0); g.Rest(2000);
        Check(g.m_X == 2, "een enorme ruk : hooguit twee vakken");
        g = fresh(); g.Rest(300); for (int i = 0; i < 1000 / frame; i++) g.Step(200, 0); g.m_X = 0; g.Rest(2000);
        Check(g.m_X <= 2, "na het stilhouden hooguit twee vakken door");
        g = fresh(); g.Rest(300); g.Step(5000, 0); g.Step(-130, 0); g.Rest(2000);
        Check(g.m_X == 0, "terug : wat nog wachtte vervalt");
        g = fresh(); g.Rest(300); for (int i = 0; i < 4; i++) g.Step(0, 0, 1); g.Rest(2000);
        Check(g.m_Y == -4 && g.m_X == 0, "wiel : vier tikken is vier regels omlaag");
        g.Step(0, 0, -1); g.Rest(500);
        Check(g.m_Y == -3 && g.m_Last.m_Y == 0, "en een terug, daarna is de stick los");
    }
    for (int frame : { 16, 33, 66 }) {
        /* Zoals het spel : een categorie verder per keer dat de rechterstick opzij gaat. */
        struct Bag { Category m_C; std::uint64_t m_Now = 5000; int m_Place = 0, m_Last = 0, m_Frame;
            void Step(int wheel) { m_Now += m_Frame; const int o = m_C.Step(m_Now, wheel); if (o != 0 && o != m_Last) m_Place += o; m_Last = o; }
            void Rest(int ms) { for (int t = 0; t < ms; t += m_Frame) Step(0); } };
        Bag b; b.m_Frame = frame;
        b.Step(1); b.Rest(500);
        Check(b.m_Place == 1 && b.m_Last == 0 && !b.m_C.Busy(b.m_Now), "tas : wiel omlaag is de volgende categorie, precies een");
        b.Step(-1); b.Rest(500);
        Check(b.m_Place == 0, "tas : wiel omhoog is de vorige");
        b.Step(1); b.Step(1); b.Rest(1000);
        Check(b.m_Place == 2, "tas : twee tikken zijn er twee");
        b.Step(50); b.Rest(3000);
        Check(b.m_Place >= 5 && b.m_Place <= 6, "tas : hard draaien schiet niet door");
        b = {}; b.m_Frame = frame; b.Step(3); b.Step(-1); b.Rest(2000);
        Check(b.m_Place <= 0, "tas : terugdraaien, wat nog wachtte vervalt");
    }
    {
        /* Het spel : midden += stick x snelheid x beeldduur / zoom. */
        const auto near = [](float a, float b) { return Abs(a - b) < 0.01f; };
        for (float speed : { 6.0f, 9.5f })
            for (float length : { 0.5f, 1.0f, 2.0f })
                Check(near(PanStick(450.0f, speed * length) * speed * length, 450.0f), "kaart : elke snelheid en beeldduur schuift even ver");
        Check(near(PanStick(-5000.0f, 6.0f) * 6.0f, -MostPan) && PanStick(100.0f, 0.0f) == 0.0f, "kaart : hooguit een half scherm per beeld, en niets zonder beeldduur");
        Check(900.0f * PanPerCount >= 1280.0f / 3.0f, "kaart : 3 cm muis is minstens een derde scherm");
        Check(RestPan * 9.5f * 2.0f < 0.01f, "kaart : vasthouden tegen de magneet schuift zelf niets");
        Check(MapSlides(1100, 1000, 0) && MapSlides(9000, 1000, 8990) && !MapSlides(9000, 1000, 8000), "kaart : met een venster erover weer per vak");
        Player p; float up = 0.0f, down = 0.0f;
        for (int i = 0; i < 20; i++) up += p.Step(1000 + i * 16, 16, 0, 0, 0, i == 0 ? -1 : 0, true, false, {}).m_Y;
        for (int i = 0; i < 20; i++) down += p.Step(2000 + i * 16, 16, 0, 0, 0, i == 0 ? 1 : 0, true, false, {}).m_Y;
        Check(up > 0.0f && down < 0.0f, "kaart : wiel omhoog is de rechterstick omhoog (dichterbij)");
    }
    {
        /* Kiezen buiten het pauzemenu : titelscherm, winkel, vensters. Loopt het spel gewoon, dan blijft een klik een slag. */
        const auto only = [](int open) { return [open](int index) { return index == open; }; };
        for (const auto& choice : Choices)
            Check(ChoiceOpen(true, false, only(choice.m_Index)) != nullptr && (ChoiceOpen(true, true, only(choice.m_Index)) != nullptr) == choice.m_Always,
                "keuze : elk scherm telt, maar tijdens gewoon spelen alleen game over");
        Check(ChoiceOpen(true, false, only(-1)) == nullptr && ChoiceOpen(false, false, only(-1)) != nullptr, "keuze : zonder Link altijd, met Link alleen met een scherm");
        for (const Screen screen : { Screen::Talk, Screen::Menu, Screen::Map }) {
            Clicks c; std::uint64_t now = 5000;
            c.Step(now, screen, 0, 0);
            Check(c.Step(now += 16, screen, Clicks::ButtonY, MouseLeft) == Clicks::ButtonA, "elk menu : links is kiezen");
            Check(c.Step(now += 16, Screen::None, Clicks::ButtonY, MouseLeft) == 0 && c.Step(now += 1000, Screen::None, Clicks::ButtonY, MouseLeft) == 0,
                "elk menu : vasthouden wordt na het sluiten nooit een slag");
            c.Step(now += 16, Screen::None, 0, 0);
            Check(c.Step(now += 16, Screen::None, Clicks::ButtonY, MouseLeft) == Clicks::ButtonY, "daarna is links weer slaan");
            Clicks k; k.Step(1000, screen, 0, 0);
            Check(k.Step(1016, screen, Clicks::ButtonA, 0) == Clicks::ButtonA && k.Step(1032, screen, Clicks::ButtonA | Clicks::ButtonY, MouseLeft) == Clicks::ButtonA
                && k.Step(1048, screen, Clicks::ButtonB, 0) == Clicks::ButtonB, "elk menu : de gewone toetsen blijven werken");
        }
    }
    std::printf("%s : %d fout\n", s_Bad == 0 ? "ALLES GOED" : "NIET GOED", s_Bad);
    return s_Bad != 0;
}
