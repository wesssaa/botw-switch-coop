#include "../plugin/overlay/source/program/partner_ui_text.hpp"

using namespace coop::partner_ui_text;

namespace {

    constexpr bool SameU16(const char16_t* a, const char16_t* b) {
        for (; *a != 0 || *b != 0; ++a, ++b)
            if (*a != *b)
                return false;
        return true;
    }

    constexpr bool Same(const char* a, const char* b) {
        for (; *a != 0 || *b != 0; ++a, ++b)
            if (*a != *b)
                return false;
        return true;
    }

    constexpr bool HeartsIs(int quarters, const char16_t* expected) {
        char16_t out[8] = {};
        Hearts(quarters, out, 8);
        return SameU16(out, expected);
    }

    constexpr bool DistanceIs(int meters, int direction, bool english, const char* expected) {
        char out[24] = {};
        Distance(meters, direction, english, out, 24);
        return Same(out, expected);
    }

    constexpr bool ClockIs(int seconds, bool own, bool english, const char* expected) {
        char out[24] = {};
        RescueClock(seconds, own, english, out, 24);
        return Same(out, expected);
    }

}

static_assert(ClockIs(92, true, false, "Redden: 1:32"));
static_assert(ClockIs(45, false, false, "Redt jou: 0:45"));
static_assert(ClockIs(120, true, true, "Rescue: 2:00"));
static_assert(ClockIs(5, false, true, "Saves you: 0:05"));
static_assert(ClockIs(0, true, false, ""));

static_assert(HeartsIs(31, u"7¾"));
static_assert(HeartsIs(84, u"21"));
static_assert(HeartsIs(1, u"¼"));
static_assert(HeartsIs(2, u"½"));
static_assert(HeartsIs(0, u"0"));
static_assert(HeartsIs(120, u"30"));
static_assert(HeartsIs(-3, u"0"));

static_assert(DirectionIndex(-1) == -1);
static_assert(DirectionIndex(0) == 0);
static_assert(DirectionIndex(22) == 0);
static_assert(DirectionIndex(23) == 1);
static_assert(DirectionIndex(90) == 2);
static_assert(DirectionIndex(338) == 0);
static_assert(DirectionIndex(337) == 7);

static_assert(DistanceIs(120, DirectionIndex(45), false, "120 m NO"));
static_assert(DistanceIs(120, DirectionIndex(45), true, "120 m NE"));
static_assert(DistanceIs(3, -1, false, "3 m"));
static_assert(DistanceIs(999, DirectionIndex(180), false, "999 m Z"));
static_assert(DistanceIs(1450, DirectionIndex(225), false, "1,5 km ZW"));
static_assert(DistanceIs(1450, DirectionIndex(225), true, "1.5 km SW"));

namespace {

    constexpr bool NameIs(const char* utf8, const char16_t* expected) {
        char16_t out[NameChars + 1] = {};
        const int len = PartnerName(utf8, out);
        return out[len] == 0 && len <= NameChars && SameU16(out, expected);
    }

}

static_assert(NameIs("Testmaat", u"Testmaat"));
static_assert(NameIs("Zoë & José-Müller", u"Zoë & José-Müll…"));
static_assert(NameIs("ABCDEFGHIJKLMNOP", u"ABCDEFGHIJKLMNOP"));
static_assert(NameIs("ABCDEFGHIJKLMNOPQ", u"ABCDEFGHIJKLMNO…"));
static_assert(NameIs("ABCDEFGHIJKLMN OPQ", u"ABCDEFGHIJKLMN…"));
static_assert(NameIs("ABCDEFGHIJKLMNO PQ", u"ABCDEFGHIJKLMNO…"));
static_assert(NameIs("ABCDEFGHIJKLMNOP   ", u"ABCDEFGHIJKLMNOP"));
static_assert(NameIs("  a \xC2\xA0 b  ", u"a b"));
static_assert(NameIs("Łukasz Åström", u"Lukasz Aström"));
static_assert(NameIs("Žižek Ţőž ſ", u"Zizek Toz s"));
static_assert(NameIs("Ýŷÿ Þór Æsir", u"Yyy Thór AEsir"));
static_assert(NameIs("Юрий Ёж", u"Yuriy Yozh"));
static_assert(NameIs("🔥Pro🔥Gamer🔥", u"ProGamer"));
static_assert(NameIs("Ｗｉｄｅ　１", u"Wide 1"));
static_assert(NameIs("e\xCC\x81" "a", u"ea"));
static_assert(NameIs("🔥👑", u""));
static_assert(NameIs("ゼルダ", u""));
static_assert(NameIs("...", u""));
static_assert(NameIs("…", u""));
static_assert(NameIs("", u""));
/* Kapotte UTF-8, ook afgebroken op de laatste byte (Name() kapt na 39 bytes af). */
static_assert(NameIs("ab\xF0\x9F\x94", u"ab"));
static_assert(NameIs("ab\xC3", u"ab"));
static_assert(NameIs("\xFF\x80 ok\xE2\x82x", u"okx"));
/* Tabel van U+0100..U+017F is even lang als het bereik. */
static_assert(NameIs("Āſ", u"As"));

/* Spelerslijst onderin : breedte begrensd, nooit voorbij de kolom. */
constexpr bool ListIs(const char* utf8, int number, const char16_t* expected, bool english = false) {
    char16_t out[ListChars + 1] = {};
    ListName(utf8, number, english, out);
    int i = 0;
    for (; expected[i] != 0; i++)
        if (out[i] != expected[i])
            return false;
    return out[i] == 0;
}
static_assert(ListIs("Link", 1, u"P1: Link"));
static_assert(ListIs("Prinses Zelda", 2, u"P2: Prinses Z…"));
static_assert(ListIs("", 3, u"P3: Speler 3") && ListIs("", 4, u"P4: Player 4", true));
static_assert(ListIs("WWWWWWWWWWWWWWWWWWWW", 2, u"P2: WWWWW…"));
static_assert(ListIs("iiiiiiiiiiiiiiiiiiii", 2, u"P2: iiiiiiiiiiiiiii…"));
static_assert(ListIs("Bartholomeus de Grote", 4, u"P4: Bartholom…"));

int main() { return 0; }
