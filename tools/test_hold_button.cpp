// Alles wordt tijdens het compileren nagerekend : -fsyntax-only met de Switch-compiler is genoeg (C++20).
#include "../plugin/overlay/source/program/hold_button.hpp"

using coop::HoldButton;
using Event = HoldButton::Event;

struct Pad {
    HoldButton m_Button;
    std::uint64_t m_Ms = 1000;
    int m_Long = 0, m_Fired = 0, m_Released = 0;

    constexpr void Play(bool down, int frames, int stepMs = 40) {
        for (int i = 0; i < frames; i++) {
            m_Ms += stepMs;
            const auto e = m_Button.Feed(down, m_Ms);
            m_Long += e == Event::Long;
            m_Fired += e == Event::Fired;
            m_Released += e == Event::Released;
        }
    }
};

constexpr bool Click() {
    Pad p;
    p.Play(true, 4);
    p.Play(false, 3);
    return p.m_Released == 1 && !p.m_Button.Fired() && p.m_Long == 0 && !p.m_Button.Active();
}

constexpr bool Hold() {
    Pad p;
    p.Play(true, 60);
    const bool once = p.m_Fired == 1 && p.m_Long == 1;
    p.Play(false, 10);
    return once && p.m_Released == 1 && p.m_Button.Fired();
}

// Na elke 10 beelden vallen er 4 weg (160 ms) : het houden loopt door.
constexpr bool Stutter() {
    Pad p;
    for (int i = 0; i < 5; i++) {
        p.Play(true, 10);
        p.Play(false, 4);
    }
    return p.m_Fired == 1 && p.m_Released == 0;
}

// Echt losgelaten : opnieuw beginnen.
constexpr bool Broken() {
    Pad p;
    p.Play(true, 25);
    p.Play(false, 10);
    const bool broken = p.m_Released == 1 && p.m_Button.HeldMs() >= 900 && !p.m_Button.Fired();
    p.Play(true, 25);
    return broken && p.m_Fired == 0;
}

// Laadscherm van 5 s midden in een korte druk : geen lang houden.
constexpr bool Stall() {
    Pad p;
    p.Play(true, 5);
    p.Play(true, 1, 5000);
    p.Play(false, 10);
    return p.m_Fired == 0 && p.m_Released == 1;
}

static_assert(Click());
static_assert(Hold());
static_assert(Stutter());
static_assert(Broken());
static_assert(Stall());

int main() { return 0; }
