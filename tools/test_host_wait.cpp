/* Regels voor als de host weg is : g++ -std=c++20 -fsyntax-only tools/test_host_wait.cpp */
#include "../plugin/overlay/source/program/host_wait.hpp"

using namespace coop::host_wait;

struct Step { std::uint64_t at; bool connected; Host host; };

/* Uitkomst na de laatste stap. */
template <std::size_t N>
constexpr bool Away(const Step (&steps)[N], bool role = false, bool* met = nullptr) {
    Rules rules;
    bool away = false;
    for (const Step& s : steps)
        away = rules.Away(s.at, s.connected, s.host, role);
    if (met != nullptr)
        *met = rules.Met();
    return away;
}
template <std::size_t N>
constexpr bool Met(const Step (&steps)[N], bool role = false) {
    bool met = false;
    Away(steps, role, &met);
    return met;
}

constexpr Host U = Host::Unknown, H = Host::NotGuest, Y = Host::Here, W = Host::Away;

/* Los spelen, nooit een server gezien : nooit stil. */
static_assert(!Away({ { 1, false, U }, { 900000, false, U } }));
/* role=guest : ook dan wachten, maar pas na de hapertijd, en zonder "de host was er". */
static_assert(!Away({ { 1, false, U }, { 8000, false, U } }, true) && Away({ { 1, false, U }, { 8001, false, U } }, true));
static_assert(!Met({ { 1, false, U }, { 8001, false, U } }, true));
/* De host zelf speelt altijd door, ook zonder server en ook met een verkeerde rol. */
static_assert(!Away({ { 1, true, H }, { 2, false, H }, { 900000, false, H } }) && !Away({ { 1, true, H }, { 900000, false, H } }, true));
/* Host weg terwijl de server draait, en server weg. */
static_assert(!Away({ { 1, true, Y }, { 100, true, W }, { 8099, true, W } }) && Away({ { 1, true, Y }, { 100, true, W }, { 8100, true, W } }));
static_assert(Away({ { 1, true, Y }, { 100, false, Y }, { 8100, false, Y } }) && Met({ { 1, true, Y }, { 100, false, Y }, { 8100, false, Y } }));
/* Opnieuw verbonden maar nog geen antwoord : het wachten loopt door ; de host terug : meteen verder. */
static_assert(Away({ { 1, true, Y }, { 100, false, Y }, { 8100, false, Y }, { 9000, true, U } }));
static_assert(!Away({ { 1, true, Y }, { 100, false, Y }, { 8100, false, Y }, { 9000, true, U }, { 9001, true, Y } }));
/* Steeds korte haperingen tellen niet op. */
static_assert(!Away({ { 1, true, Y }, { 100, true, W }, { 8000, true, Y }, { 8001, true, W }, { 16000, true, W } }));
/* Server zonder HOST (nl.7.14) : hoogstens even wachten, daarna gewoon spelen, ook na een breuk. */
static_assert(!Away({ { 1, true, U }, { 8001, true, U }, { 8002, false, U }, { 900000, false, U } }, true));
/* De gast begint voor de host. */
static_assert(Away({ { 1, true, W }, { 8001, true, W } }) && !Met({ { 1, true, W }, { 8001, true, W } }));

static_assert(SecondsLeft(1000, 1000) == 300 && SecondsLeft(1000, 1001) == 300 && SecondsLeft(1000, 2000) == 299);
static_assert(SecondsLeft(1000, 300999) == 1 && SecondsLeft(1000, 301000) == 0 && SecondsLeft(1000, 999999) == 0);

/* Opslaan tijdens het wachten. */
constexpr bool SaveFlow() {
    Save s;
    s.Begin(7);
    if (!s.Step(1000, 7, false) || s.Done())            /* meteen vragen */
        return false;
    s.Answer(1000, false);                               /* het spel mag nu niet */
    if (s.Running() || s.Step(1500, 7, false) || !s.Step(2000, 7, false))
        return false;
    s.Answer(2000, true);
    if (!s.Running() || s.Step(2100, 7, true) || !s.Running()) /* bezig : niet nog eens vragen */
        return false;
    if (s.Step(4000, 8, true) || !s.Done() || !s.Running())     /* vastgelegd, het spel ruimt nog op */
        return false;
    return !s.Step(4100, 8, false) && !s.Running() && !s.Step(200000, 8, false); /* klaar : een keer is genoeg */
}
static_assert(SaveFlow());
/* Wel gevraagd, nooit vastgelegd : hoogstens SaveTries keer. */
constexpr int Tries(bool hang) {
    Save s;
    s.Begin(0);
    int asked = 0;
    for (std::uint64_t t = 1000; t < CloseMs; t += 100) {
        if (s.Step(t, 0, hang && s.Running())) {
            s.Answer(t, true);
            asked++;
        }
    }
    return asked;
}
static_assert(Tries(false) == SaveTries && Tries(true) == 1);
/* Zolang het spel zelf al opslaat (speler, opslagplek) niet vragen ; die opslag telt ook. */
constexpr bool OtherSave() {
    Save s;
    s.Begin(3);
    return !s.Step(1000, 3, true) && !s.Step(2000, 4, false) && s.Done();
}
static_assert(OtherSave());
/* Sluiten : na vijf minuten, bij een lopende opslag later, maar nooit eindeloos. */
static_assert(!CloseNow(1000, 300999, false) && CloseNow(1000, 301000, false) && !CloseNow(1000, 301000, true));
static_assert(CloseNow(1000, 301000 + 2 * SaveMaxMs, true));

struct Line { char c[64] = {}; int len = 0; };
constexpr Line Say(bool met, int seconds, bool english, bool brief = false, bool saving = false) {
    Line t;
    (brief ? Short : Message)(met, seconds, english, t.c, sizeof(t.c), saving);
    while (t.c[t.len] != '\0')
        t.len++;
    return t;
}
constexpr bool Is(const Line& t, const char* text) {
    for (int i = 0; i <= t.len; i++)
        if (t.c[i] != text[i])
            return false;
    return true;
}
static_assert(Is(Say(true, 299, false), "De host is weg. Wachten op de host: 4:59") && Is(Say(true, 300, true), "The host is gone. Waiting for the host: 5:00"));
static_assert(Is(Say(true, 9, false), "De host is weg. Het spel sluit over 0:09") && Is(Say(false, 299, false), "Wachten tot de host er is..."));
static_assert(Is(Say(true, 61, false, true), "Host weg: 1:01") && Is(Say(false, 61, true, true), "Waiting for the host"));
static_assert(Is(Say(true, 299, false, false, true), "De host is weg. Je spel wordt opgeslagen...") && Is(Say(true, 1, true, true, true), "Saving your game"));
static_assert(Say(true, 299, false, false, true).len <= 46 && Say(true, 299, true, false, true).len <= 46 && Say(true, 9, false, true, true).len <= 23);
/* Past in de banner (46) en onder de minimap (23). */
static_assert(Say(true, 299, true).len <= 46 && Say(true, 9, true).len <= 46 && Say(false, 0, true).len <= 46);
static_assert(Say(true, 299, true, true).len <= 23 && Say(false, 0, false, true).len <= 23);

int main() { }
