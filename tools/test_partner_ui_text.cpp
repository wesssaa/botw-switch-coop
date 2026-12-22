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

int main() { return 0; }
