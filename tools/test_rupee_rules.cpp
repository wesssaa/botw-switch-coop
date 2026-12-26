/* Boekhouding van de gedeelde portemonnee : g++ -std=c++20 -fsyntax-only tools/test_rupee_rules.cpp */
#include "../plugin/overlay/source/program/rupee_rules.hpp"

#include <initializer_list>

using namespace coop::rupees;

/* Een speler met zijn eigen lijn naar de relay ; de relay rekent zoals relay.py (RUPJ, RUP, begrensd). */
struct Relay {
    std::int32_t m_Total = 0;
    std::int32_t m_Net[3] = {};   /* eigen teller per speler, zoals rupee_net in relay.py */
};
struct Player {
    Ledger m_Ledger;
    OutMsg m_Line[8] = {};
    int m_Count = 0;
    std::uint32_t m_Sent = 0;
    std::int32_t m_Money = 0;
    bool m_Full = false;
    int m_Who = 0;

    constexpr Step Sample(std::uint32_t session, bool foreign = false, bool sale = false, std::int32_t paid = 0) {
        return m_Ledger.Sample(session, m_Money, foreign, m_Sent, [this](const OutMsg& m) {
            if (m_Full || m_Count == 8)
                return false;
            m_Line[m_Count++] = m;
            return true;
        }, sale, paid);
    }
    /* Alles in de rij naar de relay ; een bekende RUPJ laat het totaal staan. */
    constexpr void Send(Relay& relay) {
        for (int i = 0; i < m_Count; i++) {
            m_Sent = m_Line[i].m_Seq;
            const OutMsg& m = m_Line[i];
            std::int32_t& net = relay.m_Net[m_Who];
            if (!m.m_Join) {
                relay.m_Total = Clamp(static_cast<std::int64_t>(relay.m_Total) + m.m_Value);
                net += m.m_Value - m.m_Own;
                continue;
            }
            if (m.m_HaveOwn) {
                relay.m_Total = Clamp(static_cast<std::int64_t>(relay.m_Total) + m.m_Own - net);
                net = m.m_Own;
            }
            m_Ledger.ReceiveNet(net, m.m_Seq);
        }
        m_Count = 0;
    }
    constexpr void Hear(const Relay& relay) {
        m_Ledger.Receive(relay.m_Total, m_Sent);
        if (m_Ledger.Pending())
            m_Ledger.Written(m_Money = m_Ledger.Target());
    }
    constexpr void Buy(std::int32_t price) { m_Money -= price; }
    /* Alles van nu melden. */
    constexpr void Tell(Relay& relay, bool sale = false) {
        Sample(1, false, sale);
        Send(relay);
        Hear(relay);
    }
    struct Save { std::int32_t m_Money, m_Net; bool m_Known; };
    constexpr Save Store() const {
        Save s {};
        s.m_Money = m_Money;
        s.m_Known = m_Ledger.Own(m_Money, s.m_Net);
        return s;
    }
    constexpr void Load(const Save& s) {
        m_Money = s.m_Money;
        m_Ledger.Load(s.m_Money, s.m_Net);
    }
};

struct Pair {
    Relay m_Relay { 100 };
    Player a, b;
    constexpr Pair() {
        b.m_Who = 1;
        for (Player* p : { &a, &b }) {
            p->m_Money = 100;
            p->Sample(1, true);
            p->Send(m_Relay);
            p->Hear(m_Relay);
        }
    }
    constexpr bool All(std::int32_t money) {
        a.Hear(m_Relay);
        b.Hear(m_Relay);
        return m_Relay.m_Total == money && a.m_Money == money && b.m_Money == money;
    }
};

/* Allebei tegelijk kopen, en een die verkoopt terwijl de ander koopt : alles precies een keer. */
constexpr bool Together() {
    Pair p;
    p.a.Buy(20);
    p.b.Buy(30);
    p.a.Sample(1);
    p.b.Sample(1);
    p.a.Send(p.m_Relay);
    p.a.Hear(p.m_Relay);
    p.b.Hear(p.m_Relay);         /* zijn eigen aankoop is nog onderweg : blijft eraf */
    if (p.b.m_Money != 50)
        return false;
    p.b.Send(p.m_Relay);
    if (!p.All(50))
        return false;
    p.a.Buy(-40);
    p.b.Buy(10);
    p.a.Sample(1);
    p.b.Sample(1);
    p.b.Send(p.m_Relay);
    p.a.Send(p.m_Relay);
    return p.All(80);
}
static_assert(Together());

/* Volle wachtrij : de aankoop wacht, en gaat daarna alsnog een keer. */
constexpr bool FullQueue() {
    Pair p;
    p.a.Buy(20);
    p.a.m_Full = true;
    if (p.a.Sample(1) != Step::Full || p.a.Sample(1) != Step::Full)
        return false;
    p.a.m_Full = false;
    if (p.a.Sample(1) != Step::Sent || p.a.Sample(1) != Step::Same)
        return false;
    p.a.Send(p.m_Relay);
    return p.All(80);
}
static_assert(FullQueue());

/* Storing : een aankoop die al weg was, een die in de rij bleef, en een zonder verbinding. De ander koopt intussen ook. */
constexpr bool Outage() {
    Pair p;
    p.a.Buy(10);
    p.a.Sample(1);
    p.a.Send(p.m_Relay);         /* aangekomen, antwoord niet meer gezien */
    p.a.Buy(5);
    p.a.Sample(1);
    p.a.m_Count = 0;             /* TakeLine gooit berichten van een oude verbinding weg */
    if (p.a.Sample(0) != Step::Offline)
        return false;
    p.a.Buy(7);
    p.a.Sample(0);
    p.b.Buy(20);
    p.b.Sample(1);
    p.b.Send(p.m_Relay);
    if (p.a.Sample(2) != Step::Rejoined || p.a.m_Count != 2 || p.a.m_Line[0].m_Value != 100 || p.a.m_Line[1].m_Value != -12)
        return false;
    p.a.Send(p.m_Relay);
    return p.All(58);
}
static_assert(Outage());

/* Een andere spelstand is geen aankoop : binnenkomen met die stand, het gedeelde totaal wint. */
constexpr bool OtherSave() {
    Pair p;
    p.a.m_Money = 900;
    if (p.a.Sample(1, true) != Step::Joined || p.a.m_Line[0].m_Join != 1 || p.a.m_Line[0].m_Value != 900)
        return false;
    p.a.Send(p.m_Relay);
    if (!p.All(100))
        return false;
    p.a.Sample(0);
    p.a.m_Money = 30;            /* zonder verbinding een andere spelstand : ook dan niet als uitgave tellen */
    p.a.Sample(0, true);
    if (p.a.Sample(2) != Step::Joined)
        return false;
    p.a.Send(p.m_Relay);
    return p.All(100);
}
static_assert(OtherSave());

/* Een totaal van voor de binnenkomst telt niet. */
constexpr bool OldTotal() {
    Player a;
    a.m_Money = 50;
    a.Sample(1, true);
    a.m_Ledger.Receive(999, 0);
    return !a.m_Ledger.Pending();
}
static_assert(OldTotal());

/* Game Over na kopen : het geld is terug, en wat de ander intussen kocht blijft betaald. */
constexpr bool BuyAndDie() {
    Pair p;
    p.a.Buy(10);
    p.a.Tell(p.m_Relay);
    const auto save = p.a.Store();
    p.a.Buy(30);
    p.a.Tell(p.m_Relay);
    p.b.Hear(p.m_Relay);
    p.b.Buy(5);
    p.b.Tell(p.m_Relay);
    p.a.Load(save);
    if (!save.m_Known || p.a.Sample(1) != Step::Loaded)
        return false;
    p.a.Send(p.m_Relay);
    if (!p.All(85))
        return false;
    p.a.Load(save);              /* nog eens dood : niet nog eens geld */
    p.a.Tell(p.m_Relay);
    return p.All(85);
}
static_assert(BuyAndDie());

/* Verkocht geld gaat terug, gevonden geld blijft. */
constexpr bool SellAndFind() {
    Pair p;
    const auto save = p.a.Store();
    p.a.Buy(-40);
    p.a.Tell(p.m_Relay, true);
    p.a.Buy(-7);
    p.a.Tell(p.m_Relay);
    if (!p.All(147))
        return false;
    p.a.Load(save);
    p.a.Tell(p.m_Relay);
    return p.All(107);
}
static_assert(SellAndFind());

/* Evenveel gevonden als betaald, tussen twee metingen : na een Game Over is alleen de aankoop terug. */
constexpr bool FindAndBuy() {
    Pair p;
    const auto save = p.a.Store();
    p.a.Buy(-20);
    p.a.m_Full = true;
    p.a.Sample(1);
    p.a.m_Full = false;
    p.a.Buy(20);
    p.a.Tell(p.m_Relay);
    p.a.Load(save);
    p.a.Tell(p.m_Relay);
    return p.All(120);
}
static_assert(FindAndBuy());

/* Opgeslagen vlak na een aankoop die nog niet gemeld was. */
constexpr bool SaveBetween() {
    Pair p;
    p.a.Buy(20);
    const auto save = p.a.Store();
    p.a.Tell(p.m_Relay);
    p.a.Buy(30);
    p.a.Tell(p.m_Relay);
    p.a.Load(save);
    p.a.Tell(p.m_Relay);
    return p.All(80);
}
static_assert(SaveBetween());

/* Spel gesloten zonder opslaan ; en een save waarin een aankoop zonder verbinding staat. */
constexpr bool CloseGame() {
    Pair p;
    const auto before = p.a.Store();
    p.a.Buy(25);
    p.a.Tell(p.m_Relay);
    p.a = Player {};
    p.a.Load(before);
    p.a.Tell(p.m_Relay);
    if (!p.All(100))
        return false;
    p.a.Sample(0);
    p.a.Buy(15);
    p.a.Sample(0);
    const auto offline = p.a.Store();
    p.a = Player {};
    p.a.Load(offline);
    p.a.Buy(-3);                 /* en meteen iets opgeraapt */
    p.a.Tell(p.m_Relay);
    return p.All(88);
}
static_assert(CloseGame());

/* Volle wachtrij bij het laden : wacht, en wordt geen uitgave. Een vreemde save draait niets terug. */
constexpr bool LoadFull() {
    Pair p;
    const auto save = p.a.Store();
    p.a.Buy(30);
    p.a.Tell(p.m_Relay);
    p.a.Load(save);
    p.a.m_Full = true;
    if (p.a.Sample(1) != Step::Full)
        return false;
    p.a.m_Full = false;
    if (p.a.Sample(1) != Step::Loaded)
        return false;
    p.a.Send(p.m_Relay);
    if (!p.All(100))
        return false;
    p.a.Buy(30);
    p.a.Tell(p.m_Relay);
    p.a.m_Money = 640;
    p.a.m_Full = true;
    p.a.Sample(1, true);
    p.a.m_Full = false;
    p.a.Tell(p.m_Relay);
    return p.All(70);
}
static_assert(LoadFull());

/* Aan een fontein betaald : die blijft open, dus het geld blijft weg. Ook als de prijs pas een meting later verspringt. */
constexpr bool Fountain() {
    for (const bool late : { false, true }) {
        Pair p;
        const auto save = p.a.Store();
        p.a.Buy(60);
        p.a.Sample(1, false, false, late ? 0 : 60);
        if (late)
            p.a.Sample(1, false, false, 60);
        p.a.Send(p.m_Relay);
        p.a.Hear(p.m_Relay);
        p.a.Buy(5);
        p.a.Tell(p.m_Relay);
        p.a.Load(save);
        p.a.Tell(p.m_Relay);
        if (!p.All(40))
            return false;
    }
    return true;
}
static_assert(Fountain());

int main() { }
