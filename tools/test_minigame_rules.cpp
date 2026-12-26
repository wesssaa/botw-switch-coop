/* Regels van de minigames (minigame_rules.hpp) : zig c++ -std=c++23 -O1 tools/test_minigame_rules.cpp */
#include "../plugin/overlay/source/program/minigame_courses.hpp"

#include <initializer_list>

using namespace coop::minigame_rules;
namespace as = coop::anim_state;

static int s_Fails = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FOUT regel %d : %s\n", __LINE__, #x); s_Fails++; } } while (0)

/* Loopt de middenlijn van een baan af in stappen van `step` m ; bij poort `skip` zoveel ernaast. */
static int Run(const Course& c, float step, std::uint8_t state, Event& last, int skip = -9, float side = 0.0f) {
    Runner r;
    r.Begin(c);
    std::uint64_t now = 1000;
    last = Event::None;
    int passed = 0;
    for (int g = 0; g < c.m_Count; g++) {
        const float* a = Before(c, g);
        const float* b = c.m_Gates[g].m_Pos;
        const float n = Far(a, b), yaw = std::atan2(b[0] - a[0], b[2] - a[2]);
        const float extra = g == c.m_Count - 1 ? 6.0f : 0.0f;
        for (float d = 0.0f; d < n + extra; d += step) {
            const float t = d / n, off = (g == skip && t > 0.3f) || g == skip + 1 ? side : 0.0f;
            const float p[3] = { a[0] + (b[0] - a[0]) * t + std::cos(yaw) * off, a[1] + (b[1] - a[1]) * t + 0.5f, a[2] + (b[2] - a[2]) * t - std::sin(yaw) * off };
            const Event e = r.Step(p, state, now += 33);
            if (e != Event::None)
                last = e;
            passed += e == Event::Passed || e == Event::Finish;
            if (Back(e) || e == Event::Finish)
                return passed;
        }
    }
    return passed;
}

int main() {
    Event last;
    for (const auto& c : coop::minigame_courses::All) {
        if (c.m_Way == Way::Shoot) {   /* geen poorten : daar gebeurt hier niets, en kijken mag */
            const float far[3] = { 0, -500, 0 };
            Runner r;
            r.Begin(c);
            CHECK(c.m_Count == 0 && r.Step(far, as::Fall, 1000) == Event::None && r.Step(far, as::Fall, 9000) == Event::None && r.Next() == 0);
            CHECK(YawAt(c, -1) == c.m_Yaw && c.m_LimitMs >= 3000);
            continue;
        }
        const std::uint8_t state = c.m_Way == Way::Fly ? as::Glide : c.m_Way == Way::Climb ? as::Climb : as::Surf;
        const std::uint8_t wrong = c.m_Way == Way::Fly ? as::Surf : as::Glide;
        for (float step : { 0.3f, 1.0f, 3.0f }) {   /* traag, gewoon, haperend */
            const int n = Run(c, step, state, last);
            if (n != c.m_Count || last != Event::Finish)
                std::printf("baan %s stap %.1f : %d van %d, uitslag %d\n", c.m_Id, static_cast<double>(step), n, c.m_Count, static_cast<int>(last));
            CHECK(n == c.m_Count && last == Event::Finish);
        }
        if (c.m_Way == Way::Fly && c.m_Own != nullptr) {   /* hangt in de lucht : de poort telt in elke houding, maar zonder doek komt hij niet ver */
            const int n = Run(c, 1.0f, wrong, last);
            CHECK(n < c.m_Count && last == Event::Landed);
        } else
            CHECK(Run(c, 1.0f, wrong, last) == 0);
        /* Langs een poort : hij telt niet, en Link moet terug. */
        if (c.m_Way != Way::Climb && c.m_Count > 3) {
            CHECK(Run(c, 1.0f, state, last, 1, c.m_Gates[1].m_Half + 4.0f) == 1);
            CHECK(Back(last));
        }
        /* Elke poort hooguit 230 m van de vorige : het korte neerzetten (250 m) kan altijd terug. */
        for (int i = 0; i < c.m_Count; i++)
            CHECK(Far(Before(c, i), c.m_Gates[i].m_Pos) < 230.0f);
        CHECK(std::strlen(c.m_Id) < 24);
    }

    /* Zweven : landen mag alleen op een platform, en daar telt de poort ook te voet. */
    {
        const Gate gates[] = { { { 0, 90, 50 }, 10 }, { { 0, 80, 100 }, 10, false, 15.0f }, { { 0, 50, 200 }, 10 } };
        const Course c { "proef", Way::Fly, { 0, 100, 0 }, 0.0f, gates, 3, 18.0f, 45.0f, 60000, "", "", 0.0f, 12, 1000.0f };
        const auto stay = [&](Runner& r, float z, float y, std::uint64_t from) {
            const float at[3] = { 0, y, z };
            Event e = Event::None;
            for (std::uint64_t t = from; t < from + 3000 && e == Event::None; t += 100)
                e = r.Step(at, as::Ground, t);
            return e;
        };
        Runner r;
        r.Begin(c);
        const float a[3] = { 0, 90, 49 }, b[3] = { 0, 90, 51 };
        CHECK(r.Step(a, as::Glide, 1000) == Event::None && r.Step(b, as::Glide, 1100) == Event::Passed);
        Runner off = r;
        CHECK(stay(off, 70, 84, 2000) == Event::Landed);
        CHECK(stay(r, 90, 76, 2000) == Event::None);                    /* geland voor de poort */
        const float in[3] = { 0, 76, 99 }, out[3] = { 0, 76, 101 };
        CHECK(r.Step(in, as::Ground, 6000) == Event::None && r.Step(out, as::Ground, 6100) == Event::Passed);
        CHECK(stay(r, 110, 76, 7000) == Event::None);                   /* en erna mag hij er nog staan */
        CHECK(stay(r, 130, 76, 11000) == Event::Landed);
    }
    for (const auto& c : coop::minigame_courses::All)
        if (c.m_Own != nullptr && c.m_Way == Way::Shoot)
            CHECK(Far(c.m_Start, coop::minigame_archery::Stand) < 0.1f && std::fabs(c.m_Yaw - coop::minigame_archery::StandYaw) < 0.001f);

    /* De zweefrace van 26-12-2026 : hier ging hij door de boog van poort 5 en 8 (opzij en boven het midden, uit het logboek), en dat telde niet.
       Met 3, 5, 15 en 30 beelden per seconde, recht en schuin. */
    for (const auto& c : coop::minigame_courses::All) {
        if (c.m_Way != Way::Fly || c.m_Own == nullptr)
            continue;
        const auto fly = [&](int gate, float side, float up, float skew, std::uint64_t ms, std::uint8_t state, Event* end = nullptr, float beyond = 20.0f) {
            Runner r;
            r.Begin(c);
            std::uint64_t now = 1000;
            for (int g = 0; g < gate; g++) {                /* de vorige netjes */
                const float yaw = YawAt(c, g), *m = c.m_Gates[g].m_Pos;
                for (float d : { -2.0f, 2.0f }) {
                    const float p[3] = { m[0] + std::sin(yaw) * d, m[1], m[2] + std::cos(yaw) * d };
                    r.Step(p, as::Glide, now += 33);
                }
                r.Placed();
            }
            const float yaw = YawAt(c, gate), *m = c.m_Gates[gate].m_Pos;
            Event got = Event::None;
            for (float d = -24.3f; d < beyond && got == Event::None; d += 10.0f * static_cast<float>(ms) / 1000.0f) {
                const float s = side + d * skew;            /* 10 m/s vooruit, 3 m/s omlaag */
                const float p[3] = { m[0] + std::sin(yaw) * d + std::cos(yaw) * s, m[1] + up - 0.3f * d, m[2] + std::cos(yaw) * d - std::sin(yaw) * s };
                got = r.Step(p, d < -8.0f ? static_cast<std::uint8_t>(as::Glide) : state, now += ms);
            }
            if (end != nullptr)
                *end = got;
            return got == Event::Passed || got == Event::Finish;
        };
        for (int g = 0; g < c.m_Count; g++)
            for (const std::uint64_t ms : { 33u, 67u, 200u, 333u }) {
                CHECK(fly(g, 3.3f, 16.6f, 0.0f, ms, as::Glide) && fly(g, 4.9f, 17.9f, 0.0f, ms, as::Glide));       /* poort 5, twee keer */
                CHECK(fly(g, -2.4f, 10.6f, 0.0f, ms, as::Glide) && fly(g, -9.4f, -11.9f, 0.0f, ms, as::Glide));    /* poort 8, twee keer */
                CHECK(fly(g, 0.0f, 38.0f, 0.0f, ms, as::Glide) && fly(g, 12.0f, 5.0f, 0.0f, ms, as::Glide));       /* de spits, en de poot */
                CHECK(fly(g, 0.0f, 8.0f, 1.0f, ms, as::Glide) && fly(g, 6.0f, 0.0f, -1.7f, ms, as::Fall));         /* schuin, tot 60 graden */
                CHECK(fly(g, 0.0f, 0.0f, 0.0f, ms, as::Ground));                                                   /* doek net dicht (uithaal in de lucht) */
                Event e = Event::None;
                const float wide = c.m_Gates[g].m_Half + 3.0f;
                CHECK(!fly(g, wide, 0.0f, 0.0f, ms, as::Glide, &e, 40.0f) && !Back(e));                             /* ernaast : nog niet meteen terug */
                CHECK(!fly(g, -wide, 0.0f, 0.0f, ms, as::Glide, &e, 60.0f) && e == Event::Missed);                  /* echt voorbij */
                CHECK(!fly(g, 0.0f, -20.0f, 0.0f, ms, as::Glide, &e, 60.0f) && e == Event::Missed);                 /* eronderdoor */
            }
        /* Haalbaar : van poort naar poort niet steiler dan een zweefdoek daalt, ook niet vlakker. */
        for (int g = 1; g < c.m_Count; g++) {
            const float* a = c.m_Gates[g - 1].m_Pos, *b = c.m_Gates[g].m_Pos;
            const float fall = (a[1] - b[1]) / Flat(a, b);
            CHECK(fall > 0.31f && fall < 0.375f);
        }
    }

    /* Vlak achter elkaar en een heel lang beeld : ook de tweede poort telt. En terugvliegen na een misser mag. */
    {
        const Gate gates[] = { { { 0, 90, 20 }, 19 }, { { 0, 85, 40 }, 19 }, { { 0, 50, 200 }, 19 } };
        const Course c { "proef", Way::Fly, { 0, 100, 0 }, 0.0f, gates, 3, 18.0f, 45.0f, 60000, "", "", 0.0f, 12, 1000.0f };
        Runner r;
        r.Begin(c);
        const float a[3] = { 0, 95, 10 }, b[3] = { 0, 88, 52 }, d[3] = { 0, 87, 53 }, off[3] = { 30, 88, 52 }, back[3] = { 30, 88, 30 }, in[3] = { 0, 88, 30 };
        CHECK(r.Step(a, as::Glide, 1000) == Event::None && r.Step(b, as::Glide, 2000) == Event::Passed && r.Step(d, as::Glide, 2033) == Event::Passed && r.Next() == 2);
        Runner t;
        t.Begin(c);
        CHECK(t.Step(a, as::Glide, 1000) == Event::None && t.Step(in, as::Glide, 2000) == Event::Passed && !t.Skipped().m_On);
        CHECK(t.Step(back, as::Glide, 3000) == Event::None && t.Step(off, as::Glide, 4000) == Event::None && t.Skipped().m_On && t.Skipped().m_Side > 29.0f);
        CHECK(t.Step(back, as::Glide, 5000) == Event::None && t.Step(in, as::Glide, 6000) == Event::None && t.Step(b, as::Glide, 7000) == Event::Passed);
        const float far[3] = { 0, 60, 130 };              /* teleport : telt niet als erdoorheen */
        t.Placed();
        CHECK(t.Step(far, as::Glide, 8000) == Event::None && t.Next() == 2);
    }

    /* De surfbaan : ook op de rand (10 m van het midden), hoog in een sprong, en hard met weinig beelden. */
    for (const auto& c : coop::minigame_courses::All) {
        if (c.m_Way != Way::Slide || c.m_Own == nullptr)
            continue;
        CHECK(c.m_Count >= 15);
        for (int g = 0; g + 1 < c.m_Count; g++) {
            CHECK(Flat(Before(c, g), c.m_Gates[g].m_Pos) > 35.0f && Flat(Before(c, g), c.m_Gates[g].m_Pos) < 100.0f && Before(c, g)[1] > c.m_Gates[g].m_Pos[1] + 5.0f);
            for (const float side : { -9.9f, 0.0f, 9.9f })
                for (const float up : { 0.8f, 4.3f, 18.0f }) {
                    Runner r;
                    r.Begin(c);
                    std::uint64_t now = 1000;
                    Event e = Event::None;
                    for (int k = 0; k <= g; k++) {
                        const float yaw = YawAt(c, k), *m = c.m_Gates[k].m_Pos;
                        r.Placed();
                        for (float d = -7.0f; d < 8.0f; d += 6.0f) {   /* 30 m/s met 5 beelden per seconde */
                            const float s = k == g ? side : 0.0f;
                            const float p[3] = { m[0] + std::sin(yaw) * d + std::cos(yaw) * s, m[1] + (k == g ? up : 0.8f), m[2] + std::cos(yaw) * d - std::sin(yaw) * s };
                            if (const Event now_e = r.Step(p, as::Surf, now += 200); now_e != Event::None)
                                e = now_e;
                        }
                    }
                    CHECK(r.Next() == g + 1 && e == Event::Passed);
                }
        }
    }

    /* Vallen, water, teleport door een poort. */
    {
        const Gate gates[] = { { { 0, 0, 50 }, 10 }, { { 0, 0, 100 }, 10 } };
        const Course c { "proef", Way::Slide, { 0, 0, 0 }, 0.0f, gates, 2, 20.0f, 30.0f, 60000, "", "", 0.0f, 12, 1000.0f };
        Runner r;
        r.Begin(c);
        const float low[3] = { 0, -40, 20 }, a[3] = { 0, 0, 49 }, b[3] = { 0, 0, 51 }, home[3] = { 0, 0, 1 };
        CHECK(r.Step(low, as::Fall, 1000) == Event::None);
        CHECK(r.Step(low, as::Fall, 1500) == Event::None);
        CHECK(r.Step(low, as::Fall, 1701) == Event::Fallen);
        r.Placed();
        CHECK(r.Step(a, as::Surf, 1800) == Event::None);
        CHECK(r.Step(b, as::Surf, 1833) == Event::Passed && r.PassedPart() > 0.49f && r.PassedPart() < 0.51f);
        CHECK(r.Next() == 1);
        r.Placed();
        CHECK(r.Step(home, as::Swim, 2000) == Event::None);
        CHECK(r.Step(home, as::Swim, 2400) == Event::Water);
        float m[12];
        MatrixAt(a, 1.5707963f, m);
        CHECK(std::fabs(m[2] - 1.0f) < 1e-5f && std::fabs(m[10]) < 1e-5f && m[3] == 0 && m[11] == 49);
    }

    /* Zweven : bij de start mag hij staan, daarna is landen het einde ; onder de volgende poort door ook. */
    {
        const Gate gates[] = { { { 0, 80, 50 }, 10 }, { { 0, 50, 130 }, 10 } };
        const Course c { "proef", Way::Fly, { 0, 100, 0 }, 0.0f, gates, 2, 18.0f, 45.0f, 60000, "", "", 0.0f, 12, 1000.0f };
        Runner r;
        r.Begin(c);
        const float edge[3] = { 0, 100, 0 }, a[3] = { 0, 80, 49 }, b[3] = { 0, 80, 51 }, wall[3] = { 20, 60, 90 }, low[3] = { 0, 31, 100 };
        for (std::uint64_t t = 1000; t < 9000; t += 500)
            CHECK(r.Step(edge, as::Ground, t) == Event::None);
        r.Placed();
        CHECK(r.Step(a, as::Glide, 9000) == Event::None && r.Step(b, as::Glide, 9033) == Event::Passed);
        CHECK(r.Step(wall, as::Climb, 10000) == Event::None && r.Step(wall, as::Climb, 11000) == Event::None);
        CHECK(r.Step(wall, as::Climb, 11600) == Event::Landed && Back(Event::Landed));
        r.Placed();
        CHECK(r.Step(low, as::Glide, 12000) == Event::None && r.Step(low, as::Glide, 12800) == Event::Fallen);
    }

    /* Klimmen : elke kant op langs een poort is goed, het zweefdoek niet, en een val van de wand wel terug. */
    {
        const Gate gates[] = { { { 0, 20, 5 }, 6, true }, { { 10, 40, 10 }, 6 } };
        const Course c { "proef", Way::Climb, { 0, 0, 0 }, 0.0f, gates, 2, 14.0f, 35.0f, 60000, "", "", 0.0f, 12, 1000.0f };
        Runner r;
        r.Begin(c);
        const float a[3] = { 1, 12, 4 }, b[3] = { 1, 16, 4 }, up[3] = { 5, 30, 8 }, foot[3] = { 0, 0, 1 };
        CHECK(r.Step(a, as::Climb, 1000) == Event::None && r.Step(b, as::Climb, 1033) == Event::Passed);
        CHECK(r.Step(up, as::Glide, 2000) == Event::None && r.Step(up, as::Glide, 2800) == Event::Glided && Back(Event::Glided));
        r.Placed();
        CHECK(r.Step(foot, as::Ground, 3000) == Event::None && r.Step(foot, as::Ground, 3800) == Event::Fallen);
    }

    /* Onze eigen klimbaan : overal op de richel telt, eronder aan de wand nog niet. */
    {
        const Gate gates[] = { { { 0, 20, 5 }, 9 }, { { 0, 40, 10 }, 8 } };
        const Own own { "proef", 0.0f, {} };
        const Course c { "proef", Way::Climb, { 0, 0, 0 }, 0.0f, gates, 2, 14.0f, 35.0f, 60000, "", "", 0.0f, 12, 1000.0f, {}, &own };
        Runner r;
        r.Begin(c);
        const float wall[3] = { 6, 16.5f, 4 }, end[3] = { 8, 18.8f, 5 };
        CHECK(r.Step(wall, as::Climb, 1000) == Event::None && r.Step(wall, as::Climb, 1033) == Event::None);
        CHECK(r.Step(end, as::Ground, 1066) == Event::Passed && r.Next() == 1);
    }

    /* Regels heen en terug. */
    {
        Status s;
        std::snprintf(s.m_Game, sizeof(s.m_Game), "surf1");
        s.m_Run = 4000000000u; s.m_Round = 2; s.m_Phase = Phase::Done; s.m_Gate = 9; s.m_Ms = 65432;
        char line[128], in[160];
        CHECK(Write(s, line, sizeof(line)) > 0);
        line[std::strlen(line) - 1] = 0;
        std::snprintf(in, sizeof(in), "MGAME 3 %s", line + 6);
        Status t; int from = 0;
        CHECK(Read(in, from, t) && from == 3 && t.m_Run == s.m_Run && t.m_Ms == 65432 && t.m_Phase == Phase::Done && !std::strcmp(t.m_Game, "surf1"));
        CHECK(!Read("MGAME 3 surf1 5 1 0 99 0 0", from, t));
        CHECK(!Read("MGAME 3 surf1 5 1 0 3 0 0 7", from, t));
        CHECK(!Read("MGAME 3 surf1", from, t));
        char text[16];
        TimeText(62345, text, sizeof(text));
        CHECK(!std::strcmp(text, "1:02.34"));
    }

    /* Beste uitslagen van de server. */
    {
        Best b; char game[24];
        CHECK(ReadBest("MBEST surf1 9 65432 9 61000 5a656c6461", game, b) && !std::strcmp(game, "surf1") && b.m_OwnMs == 65432 && b.m_Ms == 61000 && !std::strcmp(b.m_Name, "Zelda"));
        CHECK(!ReadBest("MBEST surf1 9 65432 9 61000", game, b) && !ReadBest("MBEST surf1 0 0 9 61000 5g", game, b) && !ReadBest("MBEST surf1 0 0 0 0 5a", game, b));
        CHECK(!ReadBest("MBEST surf1 9 65432 9 61000 5a65 7", game, b) && !ReadBest("MBEST -", game, b) && !ReadBest("MBEST surf1 0 0 9 61000 5a6", game, b));
        char out[4];
        CHECK(Unhex("61c3a9c3a9", out, sizeof(out)) && !std::strcmp(out, "a\xc3\xa9"));
        CHECK(Unhex("6161c3a9", out, sizeof(out)) && !std::strcmp(out, "aa"));
    }

    /* Partij van vier : de leider valt weg, iemand zegt nee, iemand blijft hangen. */
    {
        Party p;
        Status s;
        s.m_Run = 7; s.m_Round = 1;
        std::uint64_t now = 100000;
        s.m_Leader = true; s.m_Phase = Phase::Ready; p.Hear(1, s, now);
        s.m_Leader = false; p.Hear(3, s, now);
        s.m_Phase = Phase::No; p.Hear(4, s, now);
        CHECK(p.Count(now) == 2);
        CHECK(p.AllReady(1, now) && !p.AllReady(2, now));
        CHECK(!p.Lead(2, false, now));
        CHECK(p.Lead(2, true, now));
        s.m_Phase = Phase::Coming; p.Hear(3, s, now);
        CHECK(!p.AllReady(1, now));
        now += SilentMs;
        s.m_Phase = Phase::Ready; p.Hear(3, s, now);
        CHECK(p.Count(now) == 1 && p.Lead(2, false, now) && !p.Lead(4, false, now) && p.AllReady(1, now));
        CHECK(!p.Going(1, now));
        s.m_Phase = Phase::Go; p.Hear(3, s, now);
        CHECK(p.Going(1, now) && !p.Going(2, now));
        s.m_Round = 2; s.m_Phase = Phase::Coming; p.Hear(3, s, now);
        CHECK(p.NewestRound(now) == 2);
    }

    /* Heel laat bij de start : de anderen hebben ronde 1 al uit en staan klaar voor ronde 2. In ronde 1 komt er dan geen start meer, dus
       alleen aan NewestRound ziet hij dat hij verder moet (WaitReady in minigame.cpp). */
    {
        Party p;
        Status s;
        s.m_Run = 7; s.m_Round = 1;
        const std::uint64_t now = 100000;
        s.m_Phase = Phase::Playing;
        s.m_Leader = true; p.Hear(1, s, now);
        s.m_Leader = false; p.Hear(3, s, now);
        CHECK(p.Going(1, now) && p.NewestRound(now) == 1);          /* nog bezig : gewoon erachteraan */
        s.m_Round = 2; s.m_Phase = Phase::Coming;
        s.m_Leader = true; p.Hear(1, s, now);
        s.m_Leader = false; p.Hear(3, s, now);
        CHECK(!p.Going(1, now) && !p.AllReady(1, now) && !p.Lead(2, false, now) && p.NewestRound(now) == 2);
        s.m_Phase = Phase::Playing;
        s.m_Leader = true; p.Hear(1, s, now);
        s.m_Leader = false; p.Hear(3, s, now);
        CHECK(!p.Going(1, now) && !p.Lead(2, false, now) && p.NewestRound(now) == 2 && p.Going(2, now));
    }

    /* Uitslag. */
    {
        Line l[4] = { { 1, 0, 0, 5, false, false }, { 2, 0, 50000, 9, true, false }, { 3, 0, 0, 7, false, true }, { 0, 0, 48000, 9, true, false } };
        Rank(l, 4);
        CHECK(l[0].m_Id == 0 && l[0].m_Place == 1 && l[1].m_Id == 2 && l[1].m_Place == 2 && l[2].m_Id == 1 && l[2].m_Place == 0 && l[3].m_Id == 3);
        Line e[2] = { { 1, 0, 1000, 1, true, false }, { 2, 0, 1000, 1, true, false } };
        Rank(e, 2);
        CHECK(e[0].m_Place == 1 && e[1].m_Place == 1);
    }
    std::printf(s_Fails == 0 ? "minigame-regels : alles goed\n" : "minigame-regels : %d fout\n", s_Fails);
    return s_Fails != 0;
}
