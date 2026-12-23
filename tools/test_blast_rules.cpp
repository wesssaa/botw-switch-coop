/* aarch64-none-elf-g++ -fsyntax-only -std=gnu++23 tools/test_blast_rules.cpp */
#include "../plugin/overlay/source/program/blast_rules.hpp"

using namespace coop::blast_rules;

constexpr List Two() {
    List l;
    l.m_Items[0] = { 1, false, { 0, 0, 0 } };  /* onze bom */
    l.m_Items[3] = { 7, true, { 6, 0, 0 } };   /* bom van de partner */
    return l;
}
constexpr float Middle[3] = { 3, 0, 0 }, NearOurs[3] = { 1, 0, 0 }, NearTheirs[3] = { 5, 0, 0 }, Far[3] = { 30, 0, 0 };
constexpr float Right[3] = { 400, 0, 0 }, Left[3] = { -400, 0, 0 };

static_assert(FromPartner({}, Middle, Right) == 0);
static_assert(FromPartner(Two(), Middle, Right) == 0);       /* weg van onze bom */
static_assert(FromPartner(Two(), Middle, Left) == 7);        /* weg van zijn bom */
static_assert(FromPartner(Two(), NearOurs, nullptr) == 0);
static_assert(FromPartner(Two(), NearTheirs, nullptr) == 7);
static_assert(FromPartner(Two(), Far, nullptr) == 0);
