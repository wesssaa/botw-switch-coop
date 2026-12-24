/* Regels van het gedeelde weer : g++ -std=c++20 -fsyntax-only tools/test_sky_rules.cpp */
#include "../plugin/overlay/source/program/sky_rules.hpp"

using namespace coop::sky_rules;

/* Blokken zoals het spel ze leest (main+0x1431908). */
static_assert(SlotOf(0.0f) == 5 && SlotOf(59.9f) == 5);
static_assert(SlotOf(60.0f) == 0 && SlotOf(119.9f) == 0);
static_assert(SlotOf(120.0f) == 1 && SlotOf(180.0f) == 2 && SlotOf(240.0f) == 3);
static_assert(SlotOf(300.0f) == 4 && SlotOf(359.9f) == 4 && SlotOf(360.0f) == 5);

constexpr bool RoundTrip() {
    Table a, b;
    a.m_Day = b.m_Day = 12;
    for (int i = 0; i < TableSize; i++)
        a.m_Types[i] = static_cast<std::uint8_t>(i % (LastType + 1));
    char text[TableSize + 1] = {};
    ToText(a, text);
    if (a.Same(b) || !FromText(text, b) || !a.Same(b))
        return false;
    b.m_Day = 13;
    if (a.Same(b))
        return false;
    text[5] = '9';
    if (FromText(text, b))
        return false;
    text[5] = '\0'; /* te kort */
    return !FromText(text, b);
}
static_assert(RoundTrip());

/* Zon met regen : overdag, hooguit een blok per uur, nooit langer dan het uur, en ongeveer 5 op de 100 uren. */
constexpr int Hours(int days) {
    int hours = 0;
    for (int day = 0; day < days; day++)
        for (int hour = 0; hour < 24; hour++) {
            const float start = static_cast<float>(hour) * 15.0f;
            const bool begins = SunShower(day, start);
            if (begins && (hour < 6 || hour >= 18))
                return -1;
            if (SunShower(day, start + 7.0f) != begins || SunShower(day, start + 14.99f)) /* tot het halve uur, en dan weg */
                return -1;
            hours += begins;
        }
    return hours;
}
static_assert(Hours(200) > 80 && Hours(200) < 160); /* 2400 uren */
static_assert(!SunShower(-1, 100.0f));

/* Volgen van wie dichtbij is. */
static_assert(Alike(2, 4) && Alike(4, 2) && Alike(7, 5) && Alike(3, 5) && !Alike(2, 3) && !Alike(4, 5) && !Alike(0, 1));

constexpr bool Steps(Follower& f, int wanted, int actual, int own, int frames, bool allowed = true) {
    bool on = false;
    for (int i = 0; i < frames; i++)
        on = f.Step(wanted, actual, own, allowed);
    return on;
}
constexpr bool SlotChange() { /* onze klok loopt 4 s voor : niets vragen */
    Follower f;
    return !Steps(f, 0, 2, 2, 120) && !Steps(f, 2, 2, 2, 1000) && !Steps(f, 2, 0, 0, 120);
}
static_assert(SlotChange());
constexpr bool Border() { /* ander klimaat : volgen, ook als zijn weer wisselt, tot onze tabel hetzelfde zegt */
    Follower f;
    return Steps(f, 7, 0, 0, 200) && Steps(f, 7, 7, 0, 1000) && Steps(f, 2, 7, 0, 1) && !Steps(f, 1, 2, 1, 1) && !Steps(f, 1, 1, 1, 1000);
}
static_assert(Border());
constexpr bool Magic() { /* tabel gelijk maar bij hem iets anders (Wizzrobe) : volgen, en los zodra het voorbij is */
    Follower f;
    return Steps(f, 7, 0, 0, 200) && !Steps(f, 0, 7, 0, 1);
}
static_assert(Magic());
constexpr bool Locked() { /* onze tabel zegt al wat hij heeft, maar hier is het altijd helder : niet elke 6 s aan en uit */
    Follower f;
    return Steps(f, 2, 0, 2, 200) && Steps(f, 2, 2, 2, 1000);
}
static_assert(Locked());
constexpr bool Stops() { /* vast weer van een quest, schrijn, of niemand dichtbij : meteen los en opnieuw wachten */
    Follower f;
    return Steps(f, 7, 0, 0, 200) && !Steps(f, 7, 7, 0, 1, false) && !Steps(f, 7, 0, 0, 100) && Steps(f, 7, 0, 0, 100) && !Steps(f, -1, 7, 0, 1);
}
static_assert(Stops());
constexpr bool Cold() { /* hij staat in de regen, wij hoger in de sneeuw */
    Follower f;
    return !Steps(f, 2, 4, 2, 1000);
}
static_assert(Cold());

int main() { return 0; }
