// Alles wordt tijdens het compileren nagerekend : -fsyntax-only met de Switch-compiler is genoeg (C++20).
#include "../plugin/overlay/source/program/world_pulse.hpp"

#include <cstdio>

using coop::WorldPulse;

struct Game {
    WorldPulse m_Pulse;
    std::uint64_t m_Ms = 1000;
    float m_Time = 100.0f, m_Moon = 40.0f;

    // Speelt `frames` beelden van 33 ms ; geeft terug hoeveel daarvan "staat stil" waren.
    constexpr int Play(int frames, float step, std::uint64_t visit = 1) {
        int stopped = 0;
        for (int i = 0; i < frames; i++) {
            m_Ms += 33;
            m_Time += step;
            m_Moon += step;
            stopped += m_Pulse.Update(m_Ms, visit, m_Time, m_Moon);
        }
        return stopped;
    }
};

constexpr bool Check() {
    Game g;
    if (g.Play(100, 0.00833f) != 0)
        return false; // gewoon spelen
    if (g.Play(15, 0.0f) != 0)
        return false; // haperen onder een halve seconde
    if (g.Play(1, 0.0f) != 1 || g.Play(60, 0.0f) != 60)
        return false; // menu open
    g.m_Time += 1.5f;
    g.m_Moon += 3.1f;
    if (g.Play(1, 0.0f) != 1)
        return false; // klok van de sessie overgenomen in het menu : nog steeds stil
    if (g.Play(100, 0.00833f) != 0)
        return false; // menu dicht : meteen weer bezig
    if (g.Play(200, 0.0f, 2) != 0)
        return false; // Divine Beast : klok loopt daar nooit, dus niets te zeggen
    return true;
}

static_assert(Check());

int main() {
    std::puts("stilstaande wereld : OK");
    return 0;
}
