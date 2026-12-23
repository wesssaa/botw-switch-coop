/* Kiezen hoeveel je geeft (give_count.hpp). Alleen compileren :
   aarch64-none-elf-g++ -std=gnu++23 -Wall -Werror -fsyntax-only tools/test_give_count.cpp */
#include "../plugin/overlay/source/program/give_count.hpp"

using coop::GiveCount;
using coop::StickDirection;

constexpr std::uint64_t Left = 1ull << 12, Up = 1ull << 13, Right = 1ull << 14, Down = 1ull << 15;
constexpr std::uint64_t StickLeft = 1ull << 16, StickUp = 1ull << 17, StickRight = 1ull << 18, StickDown = 1ull << 19;

/* n keer kort drukken. */
constexpr int Tap(int value, int max, std::uint64_t button, int times = 1) {
    GiveCount c;
    c.Start(value, max);
    std::uint64_t now = 1000;
    c.Feed(0, now);
    for (int i = 0; i < times; i++) {
        c.Feed(button, now += 33);
        c.Feed(0, now += 33);
    }
    return c.Value();
}

/* Zo lang vasthouden, met deze tijd tussen twee lezingen. */
constexpr int Hold(int value, int max, std::uint64_t button, int ms, int frame = 33) {
    GiveCount c;
    c.Start(value, max);
    c.Feed(0, 1000);
    for (int t = 0; t <= ms; t += frame)
        c.Feed(button, 1001 + t);
    return c.Value();
}

/* Hoe lang het duurt voor dit aantal bereikt is. */
constexpr int Reach(int target, int max, std::uint64_t button, int frame) {
    int t = 0;
    while (t < 20000 && Hold(1, max, button, t, frame) < target)
        t += frame;
    return t;
}

/* Losse stappen : pijltjes en stick doen hetzelfde. */
static_assert(Tap(1, 995, 0) == 1);
static_assert(Tap(1, 995, Right) == 2 && Tap(1, 995, StickRight) == 2);
static_assert(Tap(7, 995, Left) == 6 && Tap(7, 995, StickLeft) == 6);
static_assert(Tap(1, 995, Up) == 11 && Tap(1, 995, StickUp) == 11);
static_assert(Tap(25, 995, Down) == 15 && Tap(25, 995, StickDown) == 15);
static_assert(Tap(1, 995, Right, 12) == 13);
static_assert(Tap(1, 995, 1ull << 0 | 1ull << 6) == 1);   /* andere knoppen doen niets */

/* Links vanaf 1 = alles ; verder nooit over een grens heen. */
static_assert(Tap(1, 995, Left) == 995 && Tap(1, 995, Left, 2) == 994);
static_assert(Tap(2, 995, Left, 2) == 995);
static_assert(Tap(995, 995, Right) == 995 && Tap(990, 995, Up) == 995);
static_assert(Tap(5, 995, Down) == 1 && Tap(1, 995, Down) == 1);
static_assert(Tap(1, 1, Left) == 1 && Tap(1, 1, Right) == 1 && Tap(1, 1, Up) == 1);
static_assert(Tap(50, 20, 0) == 20 && Tap(0, 20, 0) == 1 && Tap(3, 0, 0) == 1);

/* Vasthouden : eerst een stap, dan even niets, dan steeds sneller. */
static_assert(Hold(1, 995, Right, 350) == 2);
static_assert(Hold(1, 995, Right, 600) >= 4 && Hold(1, 995, Right, 600) <= 6);
static_assert(Reach(200, 995, Right, 33) < 3500 && Reach(200, 995, Right, 16) < 3500);
static_assert(Reach(200, 995, Up, 33) < 1800 && Reach(995, 995, Up, 33) < 3500);
static_assert(Hold(1, 995, Right, 20000) == 995 && Hold(1, 995, Up, 20000) == 995);
static_assert(Hold(995, 995, Left, 20000) == 1 && Hold(995, 995, Down, 20000) == 1);   /* stopt bij 1, springt dan niet */
static_assert(Hold(3, 995, Right, 2000) % 5 == 0);                                       /* snel : ronde getallen */
static_assert(Hold(1, 995, Right, 3000, 1500) <= 1 + 1 + 5 + 10);                        /* een haperend spel slaat niets over */

/* Wat al ingedrukt was bij het begin, telt pas na loslaten ; wisselen van richting is een nieuwe druk. */
constexpr bool HeldAtStart() {
    GiveCount c;
    c.Start(1, 995);
    for (int t = 0; t < 3000; t += 33)
        c.Feed(Down, 1000 + t);
    if (c.Value() != 1)
        return false;
    c.Feed(0, 4000);
    c.Feed(Right, 4033);
    if (c.Value() != 2)
        return false;
    c.Feed(Up, 4066);
    return c.Value() == 12;
}
static_assert(HeldAtStart());

/* Stick : de sterkste richting, met speling zodat hij niet trilt. */
static_assert(StickDirection(0, 0, 0) == 0 && StickDirection(0x4000, 0, 0) == 0);
static_assert(StickDirection(0x7fff, 0, 0) == StickRight && StickDirection(-0x7fff, 0, 0) == StickLeft);
static_assert(StickDirection(0, 0x7fff, 0) == StickUp && StickDirection(0, -0x7fff, 0) == StickDown);
static_assert(StickDirection(0x4000, 0, StickRight) == StickRight && StickDirection(0x2000, 0, StickRight) == 0);
static_assert(StickDirection(0x5000, 0x6000, StickRight) == StickRight);
static_assert(StickDirection(0x1000, 0x7fff, StickRight) == StickUp);
static_assert(StickDirection(-0x8000, 0, 0) == StickLeft);

int main() {}
