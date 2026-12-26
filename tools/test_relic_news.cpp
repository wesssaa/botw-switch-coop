// Test van relic_news.hpp : bij het compileren al uitgevoerd (static_assert).
#include "../plugin/overlay/source/program/relic_news.hpp"

#include <initializer_list>

using namespace coop::relic_news;

constexpr auto None = [](std::uint32_t) { return false; };
constexpr auto Has(std::initializer_list<const char*> names) {
    return [names](std::uint32_t h) {
        for (const char* n : names)
            if (Hash(n) == h)
                return true;
        return false;
    };
}
constexpr bool Is(const Line& l, const char* name, int from, bool ahead) {
    return l.m_Step != nullptr && l.m_Step->m_Hash == Hash(name) && l.m_From == from && l.m_Ahead == ahead;
}

static_assert(Hash("123456789") == 0xcbf43926u);
// Elke tekst past met een naam van 14 tekens in de banner ; stappen van een Beest staan bij elkaar.
static_assert([] {
    int previous = 0;
    for (const Step& s : Steps) {
        for (const char* t : { s.m_Nl, s.m_En }) {
            int n = 0;
            for (; t[n] != '\0'; n++) {}
            if (n == 0 || NameChars + 1 + n > 46)
                return false;
        }
        if (s.m_Beast < previous || s.m_Beast > 3)
            return false;
        previous = s.m_Beast;
    }
    return true;
}());
// Naast elkaar : gewone melding, na de verzameltijd, en maar een keer (ook als een derde speler dezelfde stap zet).
static_assert([] {
    News n;
    Line l;
    n.See(Hash("Wind_Relic_Saki"), 2, 1000, Has({ "Wind_Relic_Activated" }));
    if (n.Next(2999, l) || !n.Next(3000, l) || !Is(l, "Wind_Relic_Saki", 2, false) || n.Next(3000, l))
        return false;
    n.See(Hash("Wind_Relic_Saki"), 3, 9000, Has({ "Wind_Relic_Activated" }));
    return !n.Next(99000, l);
}());
// Wij lopen achter : « verder », maar per Beest een keer.
static_assert([] {
    News n;
    Line l;
    n.See(Hash("Fire_Relic_Storage"), 3, 0, Has({ "Fire_Relic_Activated" }));
    if (!n.Next(5000, l) || !Is(l, "Fire_Relic_Storage", 3, true) || n.Next(5000, l))
        return false;
    n.See(Hash("Fire_Relic_GoGoronCity"), 3, 6000, Has({ "Fire_Relic_Activated" }));
    return n.Next(9000, l) && Is(l, "Fire_Relic_GoGoronCity", 3, false);
}());
// Het begin is nooit « verder ». Zelf al gedaan, of geen verhaalstap : niets.
static_assert([] {
    News n;
    Line l;
    n.See(Hash("Water_Relic_Activated"), 2, 0, None);
    if (!n.Next(5000, l) || !Is(l, "Water_Relic_Activated", 2, false))
        return false;
    while (n.Next(5000, l)) {}
    n.See(Hash("Water_Relic_Step1"), 2, 6000, Has({ "Water_Relic_Step1" }));
    n.See(Hash("Clear_RemainsWater"), 2, 6000, None);
    return !n.Next(20000, l);
}());
// Twee vlak na elkaar : de laatste van het verhaal, in welke volgorde ze ook komen. Twee spelers bij twee Beesten : allebei.
static_assert([] {
    News n;
    Line l;
    n.See(Hash("Electric_Relic_Arrival"), 2, 0, Has({ "Electric_Relic_Search" }));
    n.See(Hash("Electric_Relic_Activated"), 2, 100, None);
    n.See(Hash("Wind_Relic_Activated"), 4, 200, None);
    return n.Next(5000, l) && Is(l, "Wind_Relic_Activated", 4, false) && n.Next(5000, l) && Is(l, "Electric_Relic_Arrival", 2, false)
        && !n.Next(5000, l);
}());
// Iemand komt binnen met een verdere save : stil, en daarna werkt het gewoon weer.
static_assert([] {
    News n;
    Line l;
    for (const char* s : { "Wind_Relic_Activated", "Wind_Relic_Saki", "Wind_Relic_Step1", "Fire_Relic_Activated" })
        n.See(Hash(s), 2, 0, None);
    if (n.Next(5000, l))
        return false;
    n.See(Hash("Water_Relic_Activated"), 2, 6000, None);
    return n.Next(9000, l) && Is(l, "Water_Relic_Activated", 2, false);
}());

int main() { return 0; }
