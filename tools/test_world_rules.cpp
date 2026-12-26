// Los van het spel : c++ -std=c++23 -I plugin/overlay/source/program tools/test_world_rules.cpp
#include "world_rules.hpp"

#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace coop::world_rules;

// Een nieuw spel zonder dat er iets geladen is : het kenmerk van de vorige spelstand geldt niet.
static_assert(IsNewGame({ 9, 2400 }, { 0, 287 }));
static_assert(IsNewGame({ 0, 420 }, { 0, 287 }));      // vorige spelstand nog zonder toren
// Dezelfde spelstand, verder gespeeld, of na een bloedmaan (veel vlaggen weg, de toren blijft).
static_assert(!IsNewGame({ 9, 2400 }, { 9, 2400 }));
static_assert(!IsNewGame({ 9, 2400 }, { 12, 2600 }));
static_assert(!IsNewGame({ 1, 900 }, { 1, 400 }));
static_assert(!IsNewGame({ 0, 300 }, { 0, 295 }));     // paar vlaggen die wisselen
static_assert(!IsNewGame({ 0, 0 }, { 0, 287 }));       // bijlage zonder stand
static_assert(!IsNewGame({ 0, 0 }, { 30, 3000 }));

static_assert(Open == 1 && AskJoin == 2 && AskBring == 3 && AskLink == 4 && AskHost == 5 && AskStart == 6); // tools/relay.py

int main() {
    int bad = 0;
    const auto check = [&](const char* what, bool ok) { if (!ok) { bad++; std::printf("FOUT %s\n", what); } };
    std::uint64_t id = 0;
    const char* end = nullptr;
    check("nummer", ReadId("00000000000000ff", id) && id == 0xff);
    check("met iets erachter", ReadId("0123456789abcdef 9 12", id, &end) && id == 0x0123456789abcdefull && std::strcmp(end, " 9 12") == 0);
    for (const char* text : { "", "123", "0000000000000000", "0123456789ABCDEF", "0123456789abcdefg", "0123456789abcde ", "0123456789abcdef0" })
        check(text, !ReadId(text, id));
    std::printf(bad == 0 ? "wereldregels : alles goed\n" : "wereldregels : %d fout\n", bad);
    return bad != 0;
}
