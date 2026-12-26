// zig c++ -std=c++23 tools/test_mouse_rules.cpp ; elke regel "ok" of "FOUT".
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
        Check(std::fabs(b.m_Turned / a.m_Turned - 0.5f) < 0.02f, "met de boog half zo snel");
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
        Check(std::fabs(TurnOf(1500, 0, true, t).m_Right - 37.5f) < 0.01f, "met de boog de helft");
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
    std::printf("%s : %d fout\n", s_Bad == 0 ? "ALLES GOED" : "NIET GOED", s_Bad);
    return s_Bad != 0;
}
