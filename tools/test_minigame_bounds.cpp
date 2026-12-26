/* Vangnet van de minigames (minigame_bounds.hpp) : zig c++ -std=c++23 -O1 tools/test_minigame_bounds.cpp ; met een tracks.bin erachter ook
   onze eigen banen. */
#include "../plugin/overlay/source/program/minigame_bounds.hpp"
#include "../plugin/overlay/source/program/minigame_courses.hpp"

#include <cstdio>
#include <vector>

using namespace coop::minigame_bounds;
using namespace coop::minigame_rules;
namespace ramp = coop::minigame_ramp_rules;

static int s_Fails = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FOUT regel %d (%s) : %s\n", __LINE__, s_Name, #x); s_Fails++; } } while (0)
static const char* s_Name = "";
static ramp::Track s_Tracks[ramp::MaxTracks];

/* yaw : vooruit, side : opzij (rechts min), up. */
static Off At(const Course& c, const ramp::Track* t, When when, const float from[3], float yaw, float front, float side, float up) {
    const float p[3] = { from[0] + std::sin(yaw) * front + std::cos(yaw) * side, from[1] + up, from[2] + std::cos(yaw) * front - std::sin(yaw) * side };
    return Where(c, t, when, p);
}

static void Try(const Course& c, const ramp::Track* t) {
    s_Name = c.m_Id;
    const bool own = t != nullptr;
    /* Alle vier startplekken, en een sprong. */
    for (float side : { 0.0f, 1.8f, -1.8f, 3.6f })
        for (float up : { 0.0f, 0.8f, 3.0f })
            CHECK(At(c, t, When::Before, c.m_Start, c.m_Yaw, 0, side, up) == Off::No && At(c, t, When::During, c.m_Start, c.m_Yaw, 0, side, up) == Off::No);
    /* Achter de start, opzij, eronder en erboven : overal uit. */
    const float far = own ? 24.0f : 120.0f;
    CHECK(At(c, t, When::Before, c.m_Start, c.m_Yaw, -far, 0, 1) == Off::Beside);
    CHECK(At(c, t, When::Before, c.m_Start, c.m_Yaw, 0, far, 1) == Off::Beside && At(c, t, When::Before, c.m_Start, c.m_Yaw, 0, -far, 1) == Off::Beside);
    CHECK(At(c, t, When::Before, c.m_Start, c.m_Yaw, 0, 0, own ? 25.0f : 70.0f) != Off::No);
    CHECK(At(c, t, When::Before, c.m_Start, c.m_Yaw, 0, 0, own ? -12.0f : -70.0f) == Off::Below);
    /* Bij elke poort : erin is goed, een Revali's Gale en de diepte niet. */
    for (int i = 0; i < c.m_Count; i++) {
        const Gate& g = c.m_Gates[i];
        const float yaw = YawAt(c, i);
        for (float part : { -0.9f, 0.0f, 0.9f }) {
            CHECK(At(c, t, When::During, g.m_Pos, yaw, 0, g.m_Half * part, 0) == Off::No);
            if (i + 1 == c.m_Count)
                CHECK(At(c, t, When::After, g.m_Pos, yaw, 0, g.m_Half * part, 0) == Off::No);
        }
        CHECK(At(c, t, When::During, g.m_Pos, yaw, 0, 0, own ? 65.0f : 160.0f) != Off::No);
        CHECK(c.m_Way == Way::Climb || At(c, t, When::During, g.m_Pos, yaw, 0, 0, own ? -45.0f : -160.0f) != Off::No);
    }
    /* Het midden van de baan hoort er altijd bij, en 40 m opzij nooit. */
    for (int i = 0; own && c.m_Way != Way::Fly && i < t->m_Points; i++) {
        const float yaw = ramp::YawAt(*t, i);
        CHECK(At(c, t, When::During, t->m_Point[i], yaw, 0, 0, 1) == Off::No);
        for (float side : { 1.0f, -1.0f }) {
            CHECK(At(c, t, When::During, t->m_Point[i], yaw, 0, side * (t->m_Half - 0.5f), c.m_Way == Way::Slide ? 6.0f : 1.0f) == Off::No);
            CHECK(At(c, t, When::During, t->m_Point[i], yaw, 0, side * 40.0f, 1) != Off::No);
        }
    }
}

int main(int argc, char** argv) {
    int count = 0;
    if (argc > 1)
        if (std::FILE* f = std::fopen(argv[1], "rb"); f != nullptr) {
            std::vector<std::uint8_t> file(1 << 20);
            count = ramp::Read(file.data(), static_cast<long>(std::fread(file.data(), 1, file.size(), f)), s_Tracks);
            std::fclose(f);
        }
    CHECK(argc < 2 || count > 0);
    int tried = 0;
    for (const Course& c : coop::minigame_courses::All) {
        const auto* t = c.m_Own != nullptr ? ramp::Find(s_Tracks, count, c.m_Own->m_Track) : nullptr;
        if (c.m_Own != nullptr && t == nullptr && count == 0)
            continue;                                  /* zonder tracks.bin weten we niets van onze banen */
        CHECK(c.m_Own == nullptr || t != nullptr);
        Try(c, t);
        tried++;
    }
    std::printf(s_Fails == 0 ? "vangnet : alles goed (%d banen)\n" : "%d fouten\n", s_Fails == 0 ? tried : s_Fails);
    return s_Fails != 0;
}
