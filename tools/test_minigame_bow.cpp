/* Boogschieten : welke boog, welk schot telt, en krijgt hij al zijn bogen terug ? Geen spel nodig.
   zig c++ -std=c++23 -I plugin/overlay/source/program tools/test_minigame_bow.cpp */
#include "minigame_bow_rules.hpp"
#include "minigame_save_rules.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace bow = coop::minigame_bow;
namespace save = coop::minigame_save;

static int s_Bad = 0, s_Count = 0;
static void Check(bool ok, const char* what) {
    s_Count++;
    s_Bad += !ok;
    if (!ok)
        std::printf("FOUT : %s\n", what);
}

struct Item {
    std::string name;
    int life;
    std::uint32_t bonus = 0;
    int bonusValue = 0;
    bool worn = false;
};
using Bag = std::vector<Item>;

static save::Bows List(const Bag& bag) {
    save::Bows bows;
    for (const Item& e : bag) {
        std::uint32_t h = 2166136261u;
        for (char c : e.name)
            h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
        bows.Add({ h, e.life, e.bonus, e.bonusValue });
    }
    return bows;
}

/* Een spel op papier. De tas en wat Link echt vasthoudt zijn twee dingen, zoals in het spel ; pakken komt pas later in zijn hand. */
struct Game {
    Bag bag, coop, before;
    std::size_t room = 5;
    std::string hand;
    std::uint32_t handBonus = 0;
    bool giveFails = false, handFails = false, menu = false, ground = true;
    int given = 0, cleared = 0, late = 0, handIn = 0;
    std::uint64_t now = 100000, since = 100000, ready = 0;
    bow::Steps steps;
    bow::Shots shots;

    save::Guard guard;
    save::In in;
    int saving = 0, loading = 0;

    explicit Game(Bag start) : bag(start) {
        for (const Item& e : bag)
            if (e.worn)
                hand = e.name, handBonus = e.bonus;
        in.m_WorldReady = in.m_CanStart = in.m_ServerKnows = true;
        in.m_World = 1;
    }

    void Wear(Item& item) {
        for (Item& e : bag)
            e.worn = false;
        item.worn = true;
        handIn = handFails ? 0 : 5;
    }
    void Load() { in.m_World += 2; in.m_Reads++; in.m_ReadSlot = 3; loading = 20; }
    void Do(save::Do what) {
        switch (what) {
            case save::Do::AskSave: before = bag; saving = 3; in.m_SaveBusy = true; guard.Saved(now, true); break;
            case save::Do::AskLoad: Load(); break;
            case save::Do::Compare: Do(guard.Compared(in, List(bag).Same(List(before)))); break;
            default: break;
        }
    }
    void Geared() {
        const bool guarded = guard.Now() == save::Phase::Ready;
        bow::Look l;
        Item *ours = nullptr, *spare = nullptr;
        for (Item& e : bag)
            if (bow::Ours(e.name.c_str(), e.bonus, e.life))
                ours = &e, l.m_Worn |= e.worn;
            else if (bow::Single(e.name.c_str(), e.bonus) && (spare == nullptr || e.worn))
                spare = &e;
        l.m_Have = ours != nullptr, l.m_InHand = hand == bow::Bow && handBonus == 0, l.m_Arrows = true;
        l.m_Spare = spare != nullptr, l.m_SpareWorn = bow::Single(hand.c_str(), handBonus);
        l.m_Room = bag.size() < room, l.m_Guarded = guarded, l.m_Menu = menu, l.m_Ground = ground, l.m_Waited = now - since;
        switch (steps.Next(l, now)) {
            case bow::Act::Ready: if (ready == 0) ready = now; break;
            case bow::Act::Late: if (ready == 0) ready = now; late++; break;
            case bow::Act::Clear:
                cleared++;
                for (std::size_t i = 0; i < bag.size(); i++)
                    if (!bag[i].worn) { bag.erase(bag.begin() + static_cast<long>(i)); break; }
                break;
            case bow::Act::Give: given++; if (!giveFails) bag.push_back({ bow::Bow, bow::Life }); break;
            case bow::Act::Equip: Wear(*ours); break;
            case bow::Act::EquipOther: Wear(*spare); break;
            default: break;
        }
    }
    void Frame(bool prepare) {
        now += 100;
        in.m_Now = now;
        if (saving > 0 && --saving == 0) {
            in.m_SaveBusy = false;
            if (!guard.Isolated())
                coop = bag, in.m_Commits++, in.m_CommittedSlot = 3;
        }
        if (loading > 0) {
            loading--;
            in.m_WorldReady = loading == 0;
            if (loading == 10) {
                bag = coop;
                hand.clear();
                for (const Item& e : bag)
                    if (e.worn)
                        hand = e.name, handBonus = e.bonus;
            }
        }
        if (handIn > 0 && --handIn == 0)
            for (const Item& e : bag)
                if (e.worn)
                    hand = e.name, handBonus = e.bonus;
        /* Zoals minigame::OnFrame : eerst minigame_guard, dan pas de tas. */
        Do(guard.Step(in));
        if (prepare && in.m_WorldReady)
            Geared();
    }
    void Run(int frames, bool prepare = true) { while (frames-- > 0) Frame(prepare); }
    /* Een schot : de boog in zijn hand telt, niet de tas. */
    bool Shoot() {
        now += 1000;
        const int n = static_cast<int>(coop::arrow_rules::VolleyOf(hand.c_str(), (handBonus & bow::SpreadFire) != 0));
        const std::uint64_t at = now;
        for (int i = 0; i < n; i++)
            shots.Leave(at + static_cast<std::uint64_t>(i) * 50, bow::Single(hand.c_str(), handBonus));
        for (Item& e : bag)
            if (e.worn && e.name == hand)
                e.life -= 100;
        return shots.Fair(at);
    }
};

/* Volle tas, de sterkste Lynel-boog om, twee dezelfde met andere slijtage, bogen met bonus, en zelf ook al een Sheikah-boog. */
static const Bag Full = { { "Weapon_Bow_032", 4300, 0, 0, true }, { "Weapon_Bow_032", 1200, 1, 14 }, { "Weapon_Bow_032", 1200 }, { "Weapon_Bow_028", 6000, 0x10, 0 },
    { "Weapon_Bow_033", 900, 0x40, 11 } };

int main() {
    using coop::arrow_rules::VolleyOf;
    Check(VolleyOf(bow::Bow, false) == 1 && bow::Single(bow::Bow, 0), "onze boog schiet een pijl per schot");
    Check(!bow::Single(bow::Bow, bow::SpreadFire), "met de bonus meer pijlen niet");
    for (const char* n : { "Weapon_Bow_009", "Weapon_Bow_013", "Weapon_Bow_026", "Weapon_Bow_028", "Weapon_Bow_032", "Weapon_Bow_040", "Weapon_Bow_071", "Weapon_Bow_072", "" })
        Check(!bow::Single(n, 0), n);
    Check(bow::Single("Weapon_Bow_001", 0) && bow::Single("Weapon_Bow_017", 1) && bow::Single("Weapon_Bow_036", 0), "gewone bogen wel");
    Check(bow::Ours(bow::Bow, 0, bow::Life) && !bow::Ours(bow::Bow, 0, 2000) && !bow::Ours(bow::Bow, 0x40, bow::Life) && !bow::Ours("Weapon_Bow_001", 0, bow::Life),
        "zijn eigen Sheikah-boog (minder heel, of met bonus) is niet die van iedereen");
    Check(bow::Life / 2 >= 120 * 100, "ook in een tweede ronde nooit stuk : meer dan een schot per seconde");

    { /* wat er 26-12 misging : de tas zegt de nieuwe boog, zijn hand houdt de oude */
        Game g(Full);
        g.handFails = true;
        g.guard.Enter();
        g.Run(100);
        Check(g.hand == "Weapon_Bow_032" && g.ready == 0, "tas goed maar hand niet : niet klaar");
        Check(!g.Shoot(), "en een schot met de oude boog telt niet");
        g.Run(600);
        Check(g.late > 0 && !g.Shoot(), "de anderen wachten hooguit 45 s, en ook dan telt het niet");
        g.guard.Leave();
        g.Run(60);
        Check(List(g.bag).Same(List(Full)), "alle bogen terug");
    }
    { /* gewoon, volle tas */
        Game g(Full);
        g.guard.Enter();
        g.Run(60);
        Check(g.ready != 0 && g.late == 0 && g.hand == bow::Bow && g.given == 1 && g.cleared == 1, "volle tas : een opzij, onze boog echt in zijn hand");
        for (int i = 0; i < 100; i++)
            Check(g.Shoot(), "elk schot telt");
        bow::Shots::Shot shot;
        int told = 0, arrows = 0;
        while (g.shots.Tell(g.now + 1000, shot))
            told++, arrows += shot.m_Arrows;
        Check(told > 0 && arrows == told, "een pijl per schot in het logboek");
        g.Run(1);
        Check(g.hand == bow::Bow, "honderd schoten : nog heel");
        g.guard.Leave();
        g.Run(60);
        Check(g.guard.Now() == save::Phase::Idle && List(g.bag).Same(List(Full)) && g.hand == "Weapon_Bow_032", "tijd om of gestopt : alle bogen terug, zijn eigen weer om");
        Check(List(g.coop).Same(List(Full)), "en in de save staan ze ook nog zo");
    }
    { /* wisselen tijdens de ronde */
        Game g(Full);
        g.guard.Enter();
        g.Run(60);
        g.hand = "Weapon_Bow_032";
        Check(!g.Shoot(), "Lynel-boog gepakt : telt niet");
        g.hand = "Weapon_Bow_001", g.handBonus = bow::SpreadFire;
        Check(!g.Shoot(), "boog met de bonus meer pijlen : telt niet");
        g.hand = bow::Bow, g.handBonus = 0;
        Check(g.Shoot(), "terug naar onze boog : telt weer");
        bow::Shots s;
        s.Leave(1000, true);
        Check(s.Fair(1000), "een pijl : telt");
        s.Leave(1100, true);
        Check(!s.Fair(1000) && !s.Fair(1100) && s.Count() == 1, "toch twee tegelijk : dan geen van beide");
        s.Leave(1600, true);
        Check(s.Fair(1600) && !s.Fair(1100) && s.Count() == 2, "het volgende schot telt weer, een pijl die nog vliegt houdt zijn eigen antwoord");
    }
    { /* onze boog lukt niet */
        Game g(Full);
        g.giveFails = true;
        g.guard.Enter();
        g.Run(300);
        Check(g.given == bow::MaxGiven && g.hand == "Weapon_Bow_033" && g.late == 0, "geven lukt niet : zijn eigen boog die er een schiet, niet de Lynel-boog");
        g.guard.Leave();
        g.Run(60);
        Check(List(g.bag).Same(List(Full)), "en daarna alles terug");
        Game m(Bag { { "Weapon_Bow_032", 4300, 0, 0, true }, { "Weapon_Bow_028", 6000 } });
        m.giveFails = true;
        m.guard.Enter();
        m.Run(600);
        Check(m.late > 0 && !m.Shoot(), "alleen meervoudige bogen : niemand wacht eeuwig, maar het telt niet");
    }
    { /* laat aangekomen, de anderen lopen al : een beeld klaarstaan en dan meteen aftellen. Minigame.cpp gaat dan door tot hij de boog heeft */
        const Bag lynel = { { "Weapon_Bow_032", 4300, 0, 0, true }, { "Weapon_Bow_028", 6000 }, { "Weapon_Bow_032", 1200 }, { "Weapon_Bow_032", 900 }, { "Weapon_Bow_028", 500 } };
        Game g(lynel);
        g.guard.Enter();
        while (g.guard.Now() != save::Phase::Ready)
            g.Frame(false);
        g.Frame(true);
        Check(g.ready == 0 && !g.Shoot(), "een beeld is te kort : dan telt er niets");
        g.since = g.now;
        g.Run(60);
        Check(g.ready != 0 && g.late == 0 && g.hand == bow::Bow && g.Shoot(), "onder het aftellen en spelen alsnog de boog : telt");
        g.guard.Leave();
        g.Run(60);
        Check(List(g.bag).Same(List(lynel)), "laat aangekomen : daarna ook alles terug");
    }
    { /* geen boog, menu open, in de lucht */
        Game g(Bag {});
        g.guard.Enter();
        g.Run(60);
        Check(g.ready != 0 && g.hand == bow::Bow && g.cleared == 0, "geen boog : toch een");
        g.guard.Leave();
        g.Run(60);
        Check(g.bag.empty(), "en die houdt hij niet");
        Game m(Full);
        m.menu = true;
        m.guard.Enter();
        m.Run(60);
        Check(m.given == 0 && m.cleared == 0, "menu open : van de tas afblijven");
        m.menu = false, m.ground = false;
        m.Run(60);
        Check(m.given == 1 && m.ready == 0, "in de lucht : nog niet pakken");
        m.ground = true;
        m.Run(60);
        Check(m.ready != 0 && m.given == 1, "geland : klaar, niet nog een gegeven");
    }
    /* Spel dicht, crash of stroom weg : op elk moment, ook halverwege het opzij zetten. Daarna laadt het spel save:/coop. */
    for (int stop = 0; stop < 140; stop++) {
        Game g(Full);
        g.guard.Enter();
        for (int i = 0; i < stop; i++) {
            if (i == 70)
                g.guard.Leave();
            g.Frame(true);
            if (g.ready != 0 && i < 70)
                g.Shoot();
        }
        Check(g.coop.empty() || List(g.coop).Same(List(Full)), "crash : alle bogen staan nog in de save");
    }
    /* Stoppen, verbinding weg of een weigering van de ander : op elk moment eruit. */
    for (int stop = 0; stop < 70; stop++) {
        Game g(Full);
        g.guard.Enter();
        g.Run(stop);
        g.guard.Leave();
        g.Run(80);
        Check(g.guard.Now() == save::Phase::Idle && List(g.bag).Same(List(Full)), "stoppen : alle bogen terug");
    }
    /* Game Over en Verder, of zelf een save laden : op elk moment, terwijl de tas nog bezig is. Aan de geladen tas komen we niet. */
    for (int at = 6; at < 70; at++) {
        Game g(Full);
        g.guard.Enter();
        g.Run(at);
        if (g.coop.empty())
            continue;
        g.Load();
        g.Run(80);
        Check(g.guard.Now() == save::Phase::Idle && List(g.bag).Same(List(Full)), "zelf geladen : alle bogen terug, niets aan veranderd");
    }
    { /* de vergelijking zelf */
        auto other = Full;
        std::swap(other[0], other[3]);
        Check(List(Full).Same(List(other)), "andere volgorde is gelijk");
        other = Full, other[1].life--;
        Check(List(Full).Missing(List(other)) == 1, "slijtage telt");
        other = Full, other[1].bonusValue++;
        Check(!List(Full).Same(List(other)), "bonus telt");
        other = Full, other.pop_back();
        Check(!List(Full).Same(List(other)) && !List(other).Same(List(Full)), "aantal telt");
        other = Full, other[2] = other[1];
        Check(!List(Full).Same(List(other)), "twee dezelfde in plaats van twee verschillende");
    }
    std::printf("%s : %d van %d goed\n", s_Bad == 0 ? "ALLES GOED" : "NIET GOED", s_Count - s_Bad, s_Count);
    return s_Bad != 0;
}
