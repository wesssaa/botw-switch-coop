/* Zweefrace met vaste snelheid (minigame_glide_rules.hpp) en de poorten : zig c++ -std=c++23 -O1 tools/test_minigame_glide.cpp
   Het spel is nagebootst zoals de actie "zweven" van 1.9.0 rekent (main+0xc86558) ; hoe het de daling maakt weten we niet, dus drie manieren. */
#include "../plugin/overlay/source/program/minigame_courses.hpp"
#include "../plugin/overlay/source/program/minigame_glide_rules.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

using namespace coop::minigame_rules;
using namespace coop::minigame_glide;
namespace as = coop::anim_state;

static int s_Fails = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FOUT regel %d : %s\n", __LINE__, #x); s_Fails++; } } while (0)

enum class Air { Follows, Gravity, Slows };            /* doet wat we zeggen ; trekt door ; remt naar 3 m/s toe */
struct Pilot { const char* m_Name; float m_Stick, m_Weave; bool m_LetsGo; };

struct Game {
    float m_Pos[3], m_Move[2] = {}, m_Vel[3] = {}, m_Rate = 0.87f;
    Air m_Air = Air::Follows;
    /* Een beeld van dt s : de stick telt alleen als richting. */
    void Step(float stick, float way, float dt) {
        const float f = dt * 30.0f, to[2] = { stick > StickMin ? 0.35f * std::sin(way) : 0.0f, stick > StickMin ? 0.35f * std::cos(way) : 0.0f };
        for (int i = 0; i < 2; i++) {
            const float d = to[i] - m_Move[i], most = 0.35f * 0.025f * f;
            m_Move[i] += std::clamp(d * (1.0f - std::pow(0.9f, f)), -most, most);
            const float want = m_Move[i] * 30.0f * m_Rate;
            m_Vel[i * 2] += (want - m_Vel[i * 2]) * std::min(1.0f, 8.0f * dt);
        }
        if (m_Air == Air::Gravity)
            m_Vel[1] -= 10.0f * dt;
        else if (m_Air == Air::Slows)
            m_Vel[1] += (-3.0f - m_Vel[1]) * std::min(1.0f, 6.0f * dt);
        for (int i = 0; i < 3; i++)
            m_Pos[i] += m_Vel[i] * dt;
    }
};

struct Flight { bool m_Done = false; float m_S = 0.0f, m_Low = 1e9f, m_High = -1e9f, m_Slow = 1e9f, m_Fast = 0.0f, m_End = 0.0f; };

static Flight Fly(const Course& c, const Pilot& p, Air air, float rate, float fps) {
    Flight r;
    Game g;
    g.m_Rate = rate;
    g.m_Air = air;
    /* Van de rand gesprongen en 4 m gevallen voor het doek open is. */
    const float yaw = c.m_Yaw;
    g.m_Pos[0] = c.m_Start[0] + std::sin(yaw) * 11.0f, g.m_Pos[1] = c.m_Start[1] - 3.0f, g.m_Pos[2] = c.m_Start[2] + std::cos(yaw) * 11.0f;
    g.m_Vel[1] = -8.0f;
    g.m_Move[0] = std::sin(yaw) * 0.1f, g.m_Move[1] = std::cos(yaw) * 0.1f;
    Cruise cruise;
    Runner run;
    run.Begin(c);
    const float dt = 1.0f / fps;
    float mark[3], markAt = 0.0f;
    std::memcpy(mark, g.m_Pos, sizeof(mark));
    for (float t = 0.0f; t < 200.0f; t += dt) {
        const auto now = static_cast<std::uint64_t>(1000.0f + t * 1000.0f);
        const float* to = c.m_Gates[run.Next()].m_Pos;
        const float way = std::atan2(to[0] - g.m_Pos[0], to[2] - g.m_Pos[2]) + p.m_Weave * std::sin(t * 1.3f);
        const float stick = p.m_LetsGo && std::fmod(t, 4.0f) > 2.5f ? 0.0f : p.m_Stick;
        In in;
        std::memcpy(in.m_Pos, g.m_Pos, sizeof(in.m_Pos));
        in.m_Move[0] = g.m_Move[0], in.m_Move[1] = g.m_Move[1];
        in.m_Fall = g.m_Vel[1], in.m_Facing = yaw, in.m_Stick = stick, in.m_Way = Wrap(way), in.m_Now = now;
        const Out out = cruise.Step(in);
        g.m_Move[0] = out.m_Move[0], g.m_Move[1] = out.m_Move[1], g.m_Vel[1] = out.m_Fall;
        g.Step(stick, way, dt);
        if (t - markAt >= 1.0f) {                      /* snelheid over een seconde, na het begin */
            const float v = Flat(mark, g.m_Pos) / (t - markAt);
            if (t > 6.0f)
                r.m_Slow = std::min(r.m_Slow, v), r.m_Fast = std::max(r.m_Fast, v);
            std::memcpy(mark, g.m_Pos, sizeof(mark));
            markAt = t;
        }
        const Event e = run.Step(g.m_Pos, as::Glide, now);
        if (e == Event::Passed || e == Event::Finish) {
            const float up = g.m_Pos[1] - c.m_Gates[run.Next() - 1].m_Pos[1];
            r.m_Low = std::min(r.m_Low, up), r.m_High = std::max(r.m_High, up), r.m_End = up;
        }
        r.m_S = t;
        if (e == Event::Finish) {
            r.m_Done = true;
            break;
        }
        if (Back(e))
            break;
    }
    return r;
}

int main() {
    const Course* c = nullptr;
    for (const auto& k : coop::minigame_courses::All)
        c = std::strcmp(k.m_Id, "zweefbaan2") == 0 ? &k : c;
    CHECK(c != nullptr);
    if (c == nullptr)
        return 1;

    const Pilot pilots[] = { { "stick helemaal naar voren", 1.0f, 0.0f, false }, { "stick een beetje", 0.2f, 0.0f, false }, { "laat steeds los", 1.0f, 0.0f, true }, { "slingert", 1.0f, 0.5f, false } };
    float first = 0.0f, last = 0.0f;
    for (const Pilot& p : pilots)
        for (const Air air : { Air::Follows, Air::Gravity, Air::Slows })
            for (const float rate : { 0.8f, 0.87f, 1.0f })
                for (const float fps : { 12.0f, 20.0f, 30.0f }) {
                    const Flight f = Fly(*c, p, air, rate, fps);
                    if (rate == 0.87f && fps == 20.0f)
                        std::printf("   %s, daling %d : %s in %.1f s, %.1f tot %.1f m/s, bij de poorten %.1f tot %.1f m boven het midden, finish %.1f\n", p.m_Name, static_cast<int>(air),
                            f.m_Done ? "binnen" : "NIET BINNEN", static_cast<double>(f.m_S), static_cast<double>(f.m_Slow), static_cast<double>(f.m_Fast),
                            static_cast<double>(f.m_Low), static_cast<double>(f.m_High), static_cast<double>(f.m_End));
                    /* Boog : te zien van 10 m onder tot 50 m boven het midden ; het dak is 40 m. Het platform ligt 4 m onder de finish. */
                    CHECK(f.m_Done && f.m_Low > -4.0f && f.m_High < 25.0f);
                    CHECK(f.m_Fast < Speed + 0.9f && (p.m_Weave > 0.0f || f.m_Slow > Speed - 1.2f));
                    if (p.m_Weave == 0.0f)
                        first = first == 0.0f ? f.m_S : std::min(first, f.m_S), last = std::max(last, f.m_S);
                }
    std::printf("   zonder slingeren : %.1f tot %.1f s\n", static_cast<double>(first), static_cast<double>(last));
    CHECK(last - first < 3.0f);

    /* Sturen : los is rechtdoor, opzij hooguit 75 graden per seconde, naar achteren kiest een kant en komt er. */
    {
        Cruise q;
        In in;
        in.m_Move[1] = 0.3f;
        in.m_Now = 1000;
        q.Step(in);
        for (int i = 0; i < 60; i++)
            in.m_Now += 33, q.Step(in);
        CHECK(std::fabs(q.Heading()) < 0.001f);
        in.m_Stick = 1.0f, in.m_Way = 1.5708f;
        float before = q.Heading(), most = 0.0f;
        for (int i = 0; i < 90; i++) {
            in.m_Now += 33, q.Step(in);
            most = std::max(most, std::fabs(Wrap(q.Heading() - before)) / 0.033f);
            before = q.Heading();
        }
        CHECK(most <= TurnRate + 0.02f && std::fabs(q.Heading() - 1.5708f) < 0.05f);
        for (int i = 0; i < 150; i++)
            in.m_Now += 33, in.m_Way = Wrap(1.5708f + 3.14159f + (i % 2 ? 0.05f : -0.05f)), q.Step(in);
        CHECK(std::fabs(Wrap(q.Heading() - 1.5708f - 3.14159f)) < 0.15f);
        /* Doek even dicht : opnieuw beginnen, met de snelheid en richting van dat moment. */
        in.m_Now += 2000, in.m_Stick = 0.0f, in.m_Move[0] = -0.2f, in.m_Move[1] = 0.0f, in.m_Fall = -12.0f;
        const Out out = q.Step(in);
        CHECK(std::fabs(q.Heading() + 1.5708f) < 0.01f && out.m_Fall < -11.0f && std::hypot(out.m_Move[0], out.m_Move[1]) < 0.25f);
    }

    /* Poorten : in de lucht altijd alle negen, ook na een val ; elders de vorige en de volgende drie. Eerst de volgende. */
    for (const Course& k : coop::minigame_courses::All)
        for (int next = 0; next < k.m_Count; next++) {
            const GateRange r = GatesShown(k, next);
            CHECK(r.m_End - r.m_First <= GateSlots && r.m_First <= next && r.m_End >= std::min(next + 3, k.m_Count) && r.m_End <= k.m_Count);
            CHECK(&k != c || (r.m_First == 0 && r.m_End == k.m_Count));
            bool seen[64] = {};
            for (int i = 0; i < r.m_End - r.m_First; i++) {
                const int g = GateOrder(r, next, i);
                CHECK(g >= r.m_First && g < r.m_End && !seen[g] && (i > 0 || g == next));
                seen[g] = true;
            }
        }

    std::printf(s_Fails == 0 ? "alles goed\n" : "%d fouten\n", s_Fails);
    return s_Fails != 0;
}
