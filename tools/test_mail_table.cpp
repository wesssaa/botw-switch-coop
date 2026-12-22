#include "../plugin/overlay/source/program/mail_table.hpp"

using coop::mail::State;
using Table = coop::mail::Table<3>;
using Got = Table::Got;

/* Uitgevoerd, opgeslagen, bevestigd ; komt hij nog eens, dan alleen opnieuw bevestigen. */
constexpr bool Normal() {
    Table t;
    if (t.Receive(7, "GIVX") != Got::New || t.NextOpen(0) == nullptr || t.TakeSaved(0) != 0)
        return false;
    t.Done(7, 4);
    return t.TakeSaved(4) == 0 && t.Receive(7, "GIVX") == Got::Known && t.TakeSaved(5) == 7 && t.TakeSaved(5) == 0
        && t.Receive(7, "GIVX") == Got::AckAgain && t.NextOpen(0) == nullptr && t.Loaded() == 0;
}
static_assert(Normal());

/* Doodgaan voor de eerste save : opnieuw uitvoeren, en pas na een save van daarna bevestigen. */
constexpr bool LoadedBeforeSave() {
    Table t;
    t.Receive(7, "GIVX");
    t.Done(7, 4);
    if (t.Loaded() != 1 || t.NextOpen(0) == nullptr || t.TakeSaved(9) != 0)
        return false;
    t.Done(7, 9);
    return t.TakeSaved(9) == 0 && t.TakeSaved(10) == 7;
}
static_assert(LoadedBeforeSave());

/* Bezig (tas vol) : een save of een geladen save verandert niets. */
constexpr bool Busy() {
    Table t;
    t.Receive(7, "GIVX");
    t.Find(7)->m_State = State::Busy;
    return t.TakeSaved(1) == 0 && t.Loaded() == 0 && t.NextOpen(0) == nullptr && t.Find(7)->m_State == State::Busy;
}
static_assert(Busy());

/* Vol : alleen bevestigde berichten maken plaats, de oudste eerst ; volgorde van binnenkomst blijft. */
constexpr bool Full() {
    Table t;
    t.Receive(1, "a");
    t.Receive(2, "b");
    t.Receive(3, "c");
    if (t.Receive(4, "d") != Got::Full)
        return false;
    t.Done(2, 0);
    if (t.Receive(4, "d") != Got::Full || t.TakeSaved(1) != 2 || t.Receive(4, "d") != Got::New)
        return false;
    auto* a = t.NextOpen(0);
    auto* b = t.NextOpen(a->m_Order);
    auto* c = t.NextOpen(b->m_Order);
    return a->m_Id == 1 && b->m_Id == 3 && c->m_Id == 4 && c->m_Line[0] == 'd' && t.NextOpen(c->m_Order) == nullptr;
}
static_assert(Full());
