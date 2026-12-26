/* Regels voor de kleine gebaren : g++ -std=c++20 -fsyntax-only tools/test_gesture.cpp */
#include "../plugin/overlay/source/program/gesture.hpp"

using namespace coop::gesture;

constexpr int Meetings(const float (&distance)[6], const std::uint64_t (&at)[6]) {
    Reunion r;
    int n = 0;
    for (int i = 0; i < 6; i++)
        n += r.Step(at[i], distance[i] >= 0.0f, distance[i]); /* negatief : niet te zien */
    return n;
}
/* Meteen samen, of even weg (schrijn in, laadscherm) : geen begroeting. */
static_assert(Meetings({ 3, 3, 3, 3, 3, 3 }, { 1, 2, 3, 4, 5, 6 }) == 0);
static_assert(Meetings({ 3, -1, -1, 3, 3, 3 }, { 1, 1000, 50000, 60000, 60001, 60002 }) == 0);
/* Een minuut weg of ver weg, dan vlakbij : een keer, ook als hij nog moet komen aanlopen. */
static_assert(Meetings({ 3, -1, -1, 3, 3, 3 }, { 1, 1000, 61001, 61002, 61003, 61004 }) == 1);
static_assert(Meetings({ 500, 500, 60, 20, 5, 5 }, { 1000, 70000, 70001, 70002, 70003, 70004 }) == 1);
/* Uit elkaar lopen zonder ver weg te gaan telt niet. */
static_assert(Meetings({ 5, 90, 90, 90, 5, 5 }, { 1, 2, 90000, 180000, 180001, 180002 }) == 0);

constexpr int Poses(const bool (&aimed)[5], const std::uint64_t (&at)[5]) {
    Photo p;
    int n = 0;
    for (int i = 0; i < 5; i++)
        n += p.Step(at[i], aimed[i]);
    return n;
}
static_assert(Poses({ true, true, false, true, true }, { 1, 600, 601, 700, 1300 }) == 0);
static_assert(Poses({ true, true, true, true, true }, { 1, 701, 702, 5000, 20000 }) == 1);
static_assert(Poses({ true, true, true, true, true }, { 1, 701, 702, 5000, 20701 }) == 2);

/* Matrix zonder draaiing : kijkt naar +z. */
constexpr float Ahead[12] = { 1, 0, 0, 10, 0, 1, 0, 0, 0, 0, 1, 10 };
static_assert(LooksAt(Ahead, { 10, 0, 15 }) && LooksAt(Ahead, { 12, 30, 15 }));
static_assert(!LooksAt(Ahead, { 10, 0, 5 }) && !LooksAt(Ahead, { 15, 0, 15 }) && !LooksAt(Ahead, { 10, 0, 10 }));

/* Samen gewonnen : lang genoeg, partner erbij, iets verslagen, en dan rust. */
constexpr int Wins(bool together, std::uint32_t downAfter, std::uint64_t length) {
    Fight f;
    int n = f.Step(1000, true, together, 5) + f.Step(1000 + length, true, false, downAfter);
    n += f.Step(1500 + length, false, together, downAfter);
    n += f.Step(3100 + length, false, together, downAfter);
    return n + f.Step(9000 + length, false, together, downAfter);
}
static_assert(Wins(true, 6, 5000) == 1 && Wins(true, 5, 5000) == 0 && Wins(false, 6, 5000) == 0 && Wins(true, 6, 1000) == 0);

int main() { }
