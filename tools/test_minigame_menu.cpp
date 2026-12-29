/* Knop Minigames (minigame_menu_rules.hpp). Alleen compileren :
   aarch64-none-elf-g++ -std=gnu++23 -Wall -Werror -fsyntax-only tools/test_minigame_menu.cpp */
#include "../plugin/overlay/source/program/minigame_menu_rules.hpp"

using namespace coop::minigame_menu_rules;

/* Vier spelletjes op zeven regels : alles onder elkaar, Terug eronder. Regel 2 is onze eigen knop, daar staat de cursor op. */
constexpr int Own = 2;
static_assert(Pages(7, 4) == 1 && GameAt(7, 4, 0, 0, Own) == 0 && GameAt(7, 4, 0, 3, Own) == 3 && GameAt(7, 4, 0, 4, Own) == Leave);
static_assert(GameAt(7, 4, 0, 5, Own) == Empty && GameAt(7, 4, 0, 7, Own) == Empty && GameAt(7, 4, 0, -1, Own) == Empty);
static_assert(GameAt(7, 1, 0, 0, Own) == 0 && GameAt(7, 1, 0, 1, Own) == Empty && GameAt(7, 1, 0, Own, Own) == Leave);
static_assert(Pages(7, 6) == 1 && GameAt(7, 6, 0, 5, Own) == 5 && GameAt(7, 6, 0, 6, Own) == Leave);
/* Twaalf : vijf per bladzijde, daaronder altijd "Meer" en "Terug" ; de laatste bladzijde is ook vol. */
static_assert(Pages(7, 12) == 3 && GameAt(7, 12, 1, 0, Own) == 5 && GameAt(7, 12, 2, 0, Own) == 7 && GameAt(7, 12, 2, 4, Own) == 11);
static_assert(GameAt(7, 12, 0, 5, Own) == More && GameAt(7, 12, 2, 5, Own) == More && GameAt(7, 12, 2, 6, Own) == Leave);
/* Elke minigame is te vinden, en de cursor kan nooit op een lege regel belanden. */
constexpr bool Good(int rows, int count) {
    int next = 0;
    const int leave = LeaveRow(rows, count, Own);
    if (leave < Own || leave >= rows)
        return false;
    for (int p = 0; p < Pages(rows, count); p++)
        for (int r = 0; r < rows; r++) {
            const int g = GameAt(rows, count, p, r, Own);
            if (g == next)
                next++;
            if (g >= count || g > next || (count >= Own && (g == Empty) != (r > leave)))
                return false;
            if (g >= 0 && (AloneRow(r, leave) < 0 || AloneRow(r, leave) + 2 > leave))
                return false;
        }
    return next == count;
}
static_assert(Good(4, 1) && Good(4, 3) && Good(4, 4) && Good(4, 9) && Good(7, 2) && Good(7, 4) && Good(7, 6) && Good(7, 7) && Good(7, 12) && Good(7, 13));
static_assert(AloneRow(0, 4) == 0 && AloneRow(2, 4) == 2 && AloneRow(3, 4) == 2);

constexpr bool Titles() {
    for (int rows = 4; rows <= 7; rows++)
        for (int alone = 0; alone + 2 < rows; alone++)
            if (const int t = TitleRow(rows, alone); t < 0 || t >= rows || (t >= alone && t <= alone + 2))
                return false;
    return true;
}
static_assert(Titles());
static_assert(Fit(u"Alleen spelen", 13, 202.0f) == 1.0f && Fit(u"Samen met anderen", 17, 202.0f) == 1.0f);
static_assert(Fit(u"Play alone", 10, 202.0f) == 1.0f && Fit(u"Play with others", 16, 202.0f) == 1.0f);

/* De namen van nu passen op ware grootte op de knop (202 breed) ; een lange wordt smaller. */
static_assert(Fit(u"Schildsurfen", 12, 202.0f) == 1.0f && Fit(u"Boogschieten", 12, 202.0f) == 1.0f && Fit(u"Climbing race", 13, 202.0f) == 1.0f);
static_assert(Fit(u"Schildsurfen: halfpipe", 22, 202.0f) < 1.0f && Fit(u"Schildsurfen: halfpipe", 22, 202.0f) > 0.8f);

static_assert(WhyBlocked(false, true, false, false) == Block::None && WhyBlocked(true, false, true, true) == Block::HostAway);
static_assert(WhyBlocked(false, false, false, true) == Block::Dungeon && WhyBlocked(false, true, false, true) == Block::Fight);

constexpr bool Is(std::uint32_t ms, bool english, const char* want) {
    char out[12] = {};
    const int n = Time(ms, english, out, sizeof(out));
    for (int i = 0; i <= n; i++)
        if (out[i] != want[i])
            return false;
    return true;
}
static_assert(Is(62340, false, "1:02,3") && Is(62340, true, "1:02.3") && Is(0, false, "0:00,0") && Is(59999, false, "0:59,9") && Is(725000, false, "12:05,0"));

constexpr bool Wide() {
    char16_t out[5] = {};
    return ToUtf16("\xc3\xab" "bcde", out, 5) == 4 && out[0] == u'ë' && out[3] == u'd' && out[4] == 0;
}
static_assert(Wide());

/* Menu sluiten : 120 ms B, elke 600 ms opnieuw zolang de bladzijde loopt ; niet te vroeg, niet als hij weg is, en niet eeuwig. */
static_assert(!ClosePress(999, 1000, 990) && ClosePress(1000, 1000, 990) && ClosePress(1119, 1000, 1100) && !ClosePress(1120, 1000, 1100));
static_assert(ClosePress(1650, 1000, 1640) && !ClosePress(1650, 1000, 1400) && !ClosePress(9000, 1000, 8990));
static_assert(CloseDone(1300, 1000, 1100) && !CloseDone(1299, 1000, 1100) && !CloseDone(900, 1000, 100) && CloseDone(9000, 1000, 9000));

int main() {}
