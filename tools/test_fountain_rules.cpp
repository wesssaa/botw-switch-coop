/* Fonteinen samen : g++ -std=c++20 -fsyntax-only tools/test_fountain_rules.cpp */
#include "../plugin/overlay/source/program/fountain_rules.hpp"

using namespace coop::fountain_rules;

static_assert(NextPrice(0) == 100 && NextPrice(1) == 500 && NextPrice(2) == 1000 && NextPrice(3) == 10000 && NextPrice(4) == 100);
static_assert(Behind(1, 0) && !Behind(1, 1) && !Behind(0, 0) && !Behind(1, 2) && !Behind(2, -1));
static_assert(Paid(true, 100, 500) == 100 && Paid(true, 1000, 10000) == 1000 && Paid(true, 10000, 100) == 10000);
static_assert(Paid(false, 100, 500) == 0);            /* gelijkgezet door de mod, niet betaald */
static_assert(Paid(true, 500, 500) == 0 && Paid(true, 100, 1000) == 0 && Paid(true, -1, 500) == 0);

int main() { }
