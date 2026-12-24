/* Regels voor de Koroks die opnieuw beginnen : g++ -std=c++20 -fsyntax-only tools/test_korok_reset.cpp */
#include "../plugin/overlay/source/program/korok_reset.hpp"

using namespace coop::korok_reset;

constexpr List Read(const char* text) {
    List list;
    Parse(text, list);
    return list;
}

static_assert(Read("12345678 0 0000000a").m_Tag == 0x12345678);
static_assert(!Read("12345678 0 0000000a").m_Done && Read("12345678 1 0000000a").m_Done);
static_assert(Read("12345678 0 0000000a ffffffff").m_Count == 2 && Read("12345678 0 0000000a ffffffff").Has(0xffffffff));
static_assert(!Read("12345678 0 0000000a").Has(0xb) && !List {}.Has(0));
/* Kapotte regels : geen lijst. */
static_assert(Read("12345678 0").m_Tag == 0 && Read("12345678 0 ").m_Tag == 0 && Read("").m_Tag == 0);
static_assert(Read("00000000 0 0000000a").m_Tag == 0 && Read("12345678 2 0000000a").m_Tag == 0);
static_assert(Read("12345678 0 0000000a ").m_Tag == 0 && Read("12345678 0 000000a").m_Tag == 0 && Read("12345678 0 0000000aa").m_Tag == 0);
static_assert(Read("12345678 0 0000000A").m_Tag == 0 && Read("12345678 0 00000000").m_Tag == 0);
/* 64 passen, 65 niet. */
#define FOUR "00000001 00000002 00000003 00000004"
#define SIXTEEN FOUR " " FOUR " " FOUR " " FOUR
static_assert(Read("12345678 0 " SIXTEEN " " SIXTEEN " " SIXTEEN " " SIXTEEN).m_Count == 64);
static_assert(Read("12345678 0 " SIXTEEN " " SIXTEEN " " SIXTEEN " " SIXTEEN " 00000005").m_Tag == 0);

/* 13 Koroks, niets ingeruild. */
static_assert(SeedsToTake(13, 13, 0) == 13);
static_assert(SeedsToTake(16, 13, 3) == 13);
/* Tien van de zestien ingeruild : de drie andere houden hun zaadje. */
static_assert(SeedsToTake(6, 13, 3) == 3);
static_assert(SeedsToTake(2, 13, 3) == 0 && SeedsToTake(0, 13, 0) == 0);
/* Meer zaadjes dan Koroks (gekregen) : niet meer dan er teruggezet zijn. */
static_assert(SeedsToTake(40, 13, 3) == 13);

int main() { }
