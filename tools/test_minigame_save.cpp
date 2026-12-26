/* Regels van minigame_guard : zig c++ -std=c++23 -I plugin/overlay/source/program tools/test_minigame_save.cpp */
#include "minigame_save_rules.hpp"

#include <cstdio>
#include <string>

using namespace coop::minigame_save;

static int s_Bad = 0, s_Count = 0;
static void Check(const char* what, bool ok) {
    s_Count++;
    s_Bad += !ok;
    if (!ok)
        std::printf("FOUT : %s\n", what);
}

/*
 * Een spel op papier : een vak in save:/coop, een in coop-mini, en wat Link nu bij zich heeft. Opslaan duurt 3 beelden, laden 20.
 * Elk beeld van een minigame probeert het spel ook nog eens op te slaan.
 */
struct Game {
    Guard guard;
    In in;
    Belongings link { true, 24, 2000, 150, 9, 777 }, coop = {}, mini = {}, before;
    int saving = 0, loading = 0;
    bool refuse = false, noLoad = false, wrongLoad = false, noCommit = false;
    int nope = 0;                        /* zoveel beelden zegt het spel nee tegen opslaan */
    int loadFrames = 20, slow = 0;       /* laadscherm ; zoveel beelden luistert het spel nog niet naar een laadverzoek */
    int asks = 0, loads = 0, warns = 0, shared = 0;

    Game() { in.m_WorldReady = in.m_CanStart = in.m_ServerKnows = true; in.m_Now = 1000; in.m_World = 1; in.m_Commits = 5; }

    void Save() {
        if (saving == 0 && in.m_WorldReady)
            saving = 3, in.m_SaveBusy = true;
    }
    void Load(int slot) {
        in.m_World += 2;
        in.m_Reads++;
        in.m_ReadSlot = slot;
        loading = loadFrames;
    }
    void Do_(Do what) {
        switch (what) {
            case Do::AskSave: before = link; asks++; if (!refuse && nope <= 0) Save(); guard.Saved(in.m_Now, !refuse && nope <= 0); break;
            case Do::AskLoad: loads++; if (!noLoad && slow <= 0) Load(guard.Slot()); break;
            case Do::Compare: Do_(guard.Compared(in, link == before)); break;
            case Do::Warn: warns++; break;
            default: break;
        }
    }
    void Frame() {
        in.m_Now += 100;
        slow--;
        nope--;
        if (saving > 0 && --saving == 0) {
            in.m_SaveBusy = false;
            if (guard.Isolated())
                mini = link;
            else if (!noCommit)
                coop = link, in.m_Commits++, in.m_CommittedSlot = 3;
        }
        if (loading > 0) {
            loading--;
            in.m_WorldReady = loading > loadFrames - 5 || loading == 0; /* het lezen begint voor het laadscherm */
            if (loading == 10)
                link = wrongLoad ? Belongings { true, 120, 3000, 150, 9, 777 } : coop;
        }
        Do_(guard.Step(in));
        shared += !guard.Isolated();
    }
    void Run(int frames) { while (frames-- > 0) Frame(); }
    bool Ready() { guard.Enter(); Run(20); return guard.Now() == Phase::Ready; }
    void Play() { link = { true, 120, 3000, 9999, 2, 1 }; }  /* vaste waarden van de minigame */
};

int main() {
    char path[64];
    Check("schrijven gaat naar coop-mini", MiniPath("3/game_data.sav", path, sizeof(path)) && std::string(path) == "save:/coop-mini/3/game_data.sav");
    Check("ook met coop/ ervoor", MiniPath("coop/3/coop_tx.txt", path, sizeof(path)) && std::string(path) == "save:/coop-mini/3/coop_tx.txt");
    Check("ook de instellingen", MiniPath("option.sav", path, sizeof(path)) && std::string(path) == "save:/coop-mini/option.sav");
    Check("te lang : geweigerd, nooit afgekapt", !MiniPath("3/game_data.sav", path, 20));
    Check("eerste kopie slaat onze mappen over", SkipSeed("coop") && SkipSeed("coop-mini") && SkipSeed("coop_x") && SkipSeed("seeded"));
    Check("... en neemt de echte mee", !SkipSeed("0") && !SkipSeed("option.sav") && !SkipSeed("tracker"));

    Check("stapel telt", ItemHash("Arrow", 2, 5, 0, 0) != ItemHash("Arrow", 2, 6, 0, 0));
    Check("materiaal telt", ItemHash("Item_Fruit_A", 7, 5, 0, 0) != ItemHash("Item_Fruit_A", 7, 6, 0, 0));
    Check("slijtage telt niet", ItemHash("Weapon_Sword_001", 0, 500, 0, 0) == ItemHash("Weapon_Sword_001", 0, 480, 0, 0));
    Check("bonus telt", ItemHash("Weapon_Sword_001", 0, 500, 1, 9) != ItemHash("Weapon_Sword_001", 0, 500, 0, 0));

    { /* gewone minigame */
        Game g;
        Check("begint pas als de save vastligt", g.Ready() && g.coop == g.before && g.guard.Slot() == 3);
        const auto kept = g.coop;
        g.Play();
        g.Save();
        g.Run(50);
        Check("opslaan tijdens de minigame raakt de gewone save niet", g.coop == kept && g.mini == g.link);
        g.shared = 0;
        g.guard.Leave();
        g.Run(19);
        Check("tijdens het laden nog dicht", g.guard.Isolated() && g.shared == 0);
        g.Run(10);
        Check("daarna alles terug", g.guard.Now() == Phase::Idle && !g.guard.Isolated() && g.link == kept && g.loads == 1 && g.warns == 0);
        Check("en nog een keer kan", g.Ready());
    }
    /* Stroom weg op elk moment : save:/coop is altijd een gewone stand van Link, nooit die van de minigame. */
    for (int stop = 0; stop < 120; stop++) {
        Game g;
        const auto normal = g.link;
        g.guard.Enter();
        for (int i = 0; i < stop; i++) {
            if (g.guard.Now() == Phase::Ready)
                g.Play(), g.Save();
            if (i == 60)
                g.guard.Leave();
            g.Frame();
        }
        Check("crash : gewone save heel", !g.coop.m_Known || g.coop == normal);
    }
    { /* het spel weigert */
        Game g;
        g.refuse = true;
        g.guard.Enter();
        g.Run(150);
        Check("weigert : eerst nog wachten", g.guard.Now() == Phase::Asking && g.guard.Reason() == Why::Game && !g.guard.Isolated());
        g.Run(70);
        Check("weigert : na 20 s niet, geen afscherming, elke seconde gevraagd", g.guard.Now() == Phase::Refused && !g.guard.Isolated() && g.asks >= 18 && g.asks <= 22 && !g.coop.m_Known);
        g.guard.Leave();
        Check("weigert : daarna weer gewoon", g.guard.Now() == Phase::Idle);
        g.in.m_CanStart = false;
        g.in.m_Why = Why::Event;
        g.refuse = false;
        const int asked = g.asks;
        g.guard.Enter();
        g.Run(100);
        Check("filmpje : wachten, niet vragen", g.guard.Now() == Phase::Asking && g.guard.Reason() == Why::Event && g.asks == asked);
        g.in.m_CanStart = true;
        g.Run(20);
        Check("filmpje voorbij : gewoon beginnen", g.guard.Now() == Phase::Ready && g.asks == asked + 1);
        Game l;
        l.in.m_CanStart = false;
        l.in.m_Why = Why::Menu;
        l.guard.Enter();
        l.Run(210);
        Check("menu blijft open : na 20 s niet, met de reden", l.guard.Now() == Phase::Refused && l.guard.Reason() == Why::Menu && l.asks == 0);
        for (const auto why : { Why::Pouch, Why::AutoOff, Why::OldServer, Why::NoSave }) {
            Game f;
            f.in.m_CanStart = false;
            f.in.m_Why = why;
            f.guard.Enter();
            f.Run(1);
            Check("gaat niet vanzelf over : meteen de reden", f.guard.Now() == Phase::Refused && f.guard.Reason() == why);
        }
        Game n;
        n.nope = 70;
        Check("zeven seconden nee, dan ja", (n.guard.Enter(), n.Run(100), n.guard.Now() == Phase::Ready));
        Game b;
        b.in.m_SaveBusy = true;
        b.guard.Enter();
        b.Run(30);
        Check("er wordt nog opgeslagen : wachten", b.guard.Now() == Phase::Asking && b.guard.Reason() == Why::Saving);
        b.guard.Leave();
        Check("stoppen tijdens het wachten", b.guard.Now() == Phase::Idle);
    }
    { /* geschreven, maar niet vastgelegd */
        Game g;
        g.noCommit = true;
        g.guard.Enter();
        g.Run(100);
        Check("niet vastgelegd : geen minigame", g.guard.Now() == Phase::Refused && !g.guard.Isolated());
    }
    { /* de server hoort het niet */
        Game g;
        g.in.m_ServerKnows = false;
        g.guard.Enter();
        g.Run(50);
        Check("server weet het nog niet : nog niet beginnen", g.guard.Now() == Phase::Closing && g.guard.Isolated());
        g.Run(100);
        Check("... en na 10 s weigeren, weer open", g.guard.Now() == Phase::Refused && !g.guard.Isolated() && g.loads == 0);
    }
    { /* stoppen voor het begint */
        Game g;
        g.guard.Enter();
        g.Run(2);
        g.guard.Leave();
        Check("stoppen tijdens het opslaan", g.guard.Now() == Phase::Idle && !g.guard.Isolated());
        Game h;
        h.in.m_ServerKnows = false;
        h.guard.Enter();
        h.Run(10);
        h.guard.Leave();
        h.Run(2);
        Check("stoppen vlak voor het begin : niets laden", h.guard.Now() == Phase::Idle && !h.guard.Isolated() && h.loads == 0);
    }
    { /* laden komt niet op gang */
        Game g;
        g.Ready();
        g.Play();
        g.noLoad = true;
        g.guard.Leave();
        g.Run(700);
        Check("laden lukt niet : dicht blijven, een melding", g.guard.Now() == Phase::Stuck && g.guard.Isolated() && g.warns == 1);
        g.noLoad = false;
        g.Run(400);
        Check("lukt het later toch, dan is alles goed", g.guard.Now() == Phase::Idle && g.link == g.coop);
    }
    { /* er komt iets anders terug */
        Game g;
        g.Ready();
        g.wrongLoad = true;
        g.guard.Leave();
        g.Run(400);
        Check("andere harten terug : nooit open", g.guard.Isolated() && g.warns == 1 && g.guard.GaveUp());
        const auto kept = g.coop;
        g.shared = 0;
        for (int i = 0; i < 60; i++)
            g.Save(), g.Run(100);
        Check("... na twee keer laden stopt het, tien minuten lang", g.loads == 2 && g.guard.Isolated() && g.shared == 0 && g.coop == kept);
        Check("... en de speler hoort het elke minuut", g.warns >= 9 && g.warns <= 11);
        g.Load(g.guard.Slot());
        g.Run(10);
        Check("... zelf hetzelfde punt laden : dicht tot de wereld er is", g.guard.Isolated());
        g.Run(20);
        Check("... en dan is het klaar, zonder nog een keer laden", g.guard.Now() == Phase::Idle && g.guard.OwnLoad() && g.loads == 2);
        Check("... en een volgende minigame kan", (g.wrongLoad = false, g.Ready()));
    }
    { /* een keer anders, dan goed */
        Game g;
        g.Ready();
        g.wrongLoad = true;
        g.guard.Leave();
        g.Run(25);
        g.wrongLoad = false;
        g.Run(100);
        Check("tweede keer goed : open, geen melding", g.guard.Now() == Phase::Idle && g.link == g.before && g.loads == 2 && g.warns == 0);
    }
    { /* trage laptop : 22 s doof voor het verzoek, dan 60 s laadscherm */
        Game g;
        g.Ready();
        g.Play();
        g.slow = 220;
        g.loadFrames = 600;
        g.guard.Leave();
        g.Run(1000);
        Check("traag laden : gewoon terug, geen melding", g.guard.Now() == Phase::Idle && g.link == g.before && g.warns == 0);
    }
    { /* speler laadt zelf iets, of Game Over en Verder */
        Game g;
        g.Ready();
        g.Play();
        g.Load(6);
        g.Run(10);
        Check("zelf geladen : dicht tot de wereld er is", g.guard.Isolated());
        g.Run(20);
        Check("zelf geladen : die telt, wij laden niets", g.guard.Now() == Phase::Idle && g.guard.OwnLoad() && g.loads == 0);
        Game n;
        n.Ready();
        n.in.m_World++;      /* nieuw spel : geen save gelezen, en het laadscherm is al voorbij */
        n.Run(100);
        Check("nieuw spel : eerst nog dicht", n.guard.Isolated());
        n.Run(900);
        Check("nieuw spel : daarna open", n.guard.Now() == Phase::Idle);
    }
    std::printf("%d / %d goed\n", s_Count - s_Bad, s_Count);
    return s_Bad != 0;
}
