// Test van wild_horse_rules.hpp : bij het compileren al uitgevoerd (static_assert).
#include "../plugin/overlay/source/program/wild_horse_rules.hpp"

using namespace coop::wild_horse_rules;

constexpr bool NumbersDiffer() {
    for (const Tag& a : Tags)
        for (int i = 0; i < MaxPerTag; i++) {
            if (NumberOf(a.m_Hash, i) == 0)
                return false;
            for (const Tag& b : Tags)
                for (int j = 0; j < MaxPerTag; j++)
                    if ((a.m_Hash != b.m_Hash || i != j) && NumberOf(a.m_Hash, i) == NumberOf(b.m_Hash, j))
                        return false;
        }
    return true;
}
static_assert(NumbersDiffer());

/* Elk punt is het dichtst bij zichzelf, ook voor een paard dat er 5 m naast staat. */
constexpr bool TagsApart() {
    for (const Tag& t : Tags)
        if (TagAt({ t.m_Pos[0] + 5.0f, t.m_Pos[1], t.m_Pos[2] }) != t.m_Hash)
            return false;
    return true;
}
static_assert(TagsApart() && TagAt({ 0.0f, 0.0f, 0.0f }) == 0);
static_assert(TagAt({ -1189.3f, 171.3f, 2633.6f }) == 0x2edccf87u);

static_assert(KindOf("GameRomHorse") == Kind::Herd && KindOf("GameRomHorse01") == Kind::Herd && KindOf("GameRomHorse20") == Kind::Herd);
static_assert(KindOf("GameRomHorse00L") == Kind::Placed && KindOf("GameRomHorseNushi") == Kind::Placed && KindOf("GameRomHorseZelda") == Kind::Placed
    && KindOf("GameRomHorseBone") == Kind::Placed);
static_assert(KindOf("GameRomHorse21") == Kind::None && KindOf("GameRomHorse00") == Kind::None && KindOf("GameRomHorseEpona") == Kind::None
    && KindOf("GameRomHorse00S") == Kind::None && KindOf("GameRomHorseSaddle_00") == Kind::None && KindOf("GameRomHorseReins_01") == Kind::None
    && KindOf("CoopHorse_L") == Kind::None && KindOf("Animal_Horse_A") == Kind::None && KindOf("") == Kind::None && KindOf(nullptr) == Kind::None);

static_assert(InHands(false, 3.0f) && !InHands(false, 8.0f) && InHands(true, 8.0f) && !InHands(true, 13.0f));

static_assert(MayRemove(false, false, false, 30.0f, 0) && MayRemove(false, false, true, 30.0f, 0)); // rijden op een ander paard mag
static_assert(!MayRemove(false, false, false, 2.0f, 500) && MayRemove(false, false, false, 2.0f, 1500)); // eerst even kijken
static_assert(!MayRemove(false, false, true, 1.0f, 9000));                                             // we zitten er zelf op
static_assert(!MayRemove(true, false, false, 50.0f, 9000) && !MayRemove(false, true, false, 50.0f, 9000)); // van ons, of uit de stal

int main() { return 0; }
