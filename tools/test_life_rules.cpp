/* aarch64-none-elf-g++ -fsyntax-only -std=gnu++23 tools/test_life_rules.cpp */
#include "../plugin/overlay/source/program/life_rules.hpp"

using coop::life_rules::Pending;

constexpr Pending Of(int life, int before) {
    Pending p;
    p.Add(life, before);
    return p;
}
constexpr Pending Two(int life, int before, int life2, int before2) {
    Pending p = Of(life, before);
    p.Add(life2, before2);
    return p;
}

/* Tegelijk vanaf 100 : wij 20, de partner 30. Beide kanten komen op 50. */
static_assert(Of(70, 100).Target(80, true) == 50);
static_assert(Of(80, 100).Target(70, true) == 50);
/* Na elkaar : niets dubbel. */
static_assert(Of(50, 80).Target(80, true) == 50);
/* Zonder klap van ons, of zonder het leven van ervoor : zoals het was. */
static_assert(Of(70, 100).Target(80, false) == 70);
static_assert(Of(70, 0).Target(80, true) == 70);
/* Twee klappen van de partner in een ronde. */
static_assert(Two(80, 100, 60, 80).Target(70, true) == 30);
static_assert(Two(80, 100, 60, 0).Target(100, false) == 60);
/* Samen genoeg voor de dood : 1 over, nooit 0 of eronder. Een echte dood blijft 0. */
static_assert(Of(10, 60).Target(20, true) == 1);
static_assert(Of(0, 60).Target(20, true) <= 0);
static_assert(Of(0, 0).Target(20, false) == 0);
/* Onzin : leven ervoor lager dan erna. */
static_assert(Of(70, 40).Target(80, true) == 70);
