#pragma once

#include <cstddef>
#include <cstdint>

/*
 * Minigames samen spelen (klaar\v13-minigames-plan.md). Dit is de afspraak tussen de delen : het menu (minigame_menu) leest en vraagt,
 * minigame.cpp speelt, minigame_guard bewaakt de saves en het delen. Alles op de speldraad, tenzij er iets anders staat.
 *
 * Uit tenzij minigames=1 in botw-coop.txt staat (config::g_Minigames) : dan is Count() 0, toont het menu geen knop en gebeurt er niets.
 */
namespace coop::minigame {

    enum class State : int {
        Off,       /* niets aan de hand */
        Saving,    /* minigame_guard legt eerst de gewone save vast */
        Inviting,  /* de anderen kunnen ja of nee zeggen */
        Traveling, /* op weg naar de startplek */
        Ready,     /* op de startplek : uitleg lezen, wachten tot iedereen er is */
        Countdown, /* 3, 2, 1 */
        Playing,
        Finished,  /* over de finish, of de tijd is om : uitslag in beeld */
        Leaving,   /* minigame_guard laadt de gewone save */
    };

    struct Info {
        const char* m_Id;      /* vast, komt ook in berichten en in het bestand met beste tijden ; nooit wijzigen */
        const char* m_NameNl;
        const char* m_NameEn;
        int m_MinPlayers, m_MaxPlayers;
    };

    /* De lijst voor het menu. 0 : minigames staan uit. */
    int Count();
    const Info& Get(int index);
    bool Offered(int index);        /* hoort in de lijst : een baan in het landschap alleen als onze eigen baan van die soort er niet is */

    State Now();                    /* elke draad */
    bool Active();                  /* elke draad ; alles behalve Off */
    int Current();                  /* welke minigame, -1 : geen */

    /* Vanuit het menu. together : de anderen krijgen de vraag of ze meedoen. false : kan nu niet, Reason() zegt waarom. */
    bool Start(int index, bool together);
    void Restart();                 /* nog eens, met dezelfde spelers ; samen pas na de finish */
    bool Together();                /* wij spelen (of speelden) deze ronde met anderen */
    int Racing();                   /* zoveel anderen zijn nog bezig in deze ronde */
    void ToCheckpoint();            /* laatste poort of de start ; de klok loopt door */
    void Leave();                   /* stoppen ; de anderen spelen door */

    /* Waarom de laatste Start niet doorging, in de taal van de mod ; "" : geen reden. */
    const char* Reason();

    /* Een ander vraagt of wij meedoen. false : geen vraag. from : nummer van de verbinding (players::Info::m_Id). */
    struct Invite {
        int m_Index = -1;
        int m_From = 0;
        int m_SecondsLeft = 0;
    };
    bool Invited(Invite& out);
    void Answer(bool join);         /* ook na de uitslag : nog eens (ja) of terug (nee) */

    /* Uitslag en tussenstand, de beste bovenaan. Geeft het aantal regels (0 : er loopt niets). */
    struct Result {
        int m_Id = 0;                 /* players::Info::m_Id ; 0 : jijzelf */
        int m_Place = 0;              /* 1 is de winnaar ; 0 : nog niet binnen */
        std::uint32_t m_TimeMs = 0;   /* eindtijd ; nog niet binnen : tijd tot nu toe */
        int m_Gate = 0, m_Gates = 0;  /* gehaalde poorten ; bij m_Points het aantal punten, en 0 */
        bool m_Points = false;        /* de meeste punten wint, niet de snelste tijd */
        bool m_Done = false;          /* over de finish */
        bool m_Gone = false;          /* gestopt of weggevallen */
        bool m_Best = false;          /* zijn eigen beste tijd tot nu toe */
    };
    constexpr int MaxResults = 4;
    int Results(Result (&out)[MaxResults]);

    bool ResultOn();                /* elke draad : de uitslag hoort nu in beeld (even na de finish, en nog eens als iedereen binnen is) */
    bool Record(char* out, std::size_t cap);   /* elke draad : "Record: naam 1:02.34" bij de uitslag. false : geen */

    /* Eigen beste tijd op deze baan, 0 : nog geen. De server bewaart hem per wereld, buiten de save van het spel. */
    std::uint32_t BestMs(int index);
    /* Een spel om punten (boogschieten) : dan is BestMs 0 en telt dit. */
    bool ByPoints(int index);
    int BestPoints(int index);

    void OnFrame();                 /* elk beeld */

    /* Netwerkdraad : regel van een andere speler (MGAME, minigame_rules.hpp), en onze eigen regels voor de server. */
    bool OnLine(const char* line);
    int TakeLines(char* out, int cap);

    /* Elke draad (pad) : tijdens het aftellen geen knoppen en geen linkerstick naar het spel ; rondkijken mag. */
    bool HoldPads();
    bool Playing(int id);           /* speldraad : deze andere speler is nu met een minigame bezig */
    std::uint64_t Press();          /* knoppen die de mod even indrukt : ZL om de camera achter Link te zetten, B om een wand los te laten */
    /* Elke draad (pad) : wat in een minigame niet mag gaat niet naar het spel (minigame_lock). look : de rechterstick. */
    std::uint64_t FilterPad(std::uint64_t buttons, int lookX, int lookY);

#ifdef COOP_REMOTE_PAD
    /* Proef zonder menu, speldraad (warp::DebugTravelNear, x = 9400 + code) : 0 surfen, 2 zweven, 3 klimmen, 4 boogschieten, samen ;
       5..9 hetzelfde op de oude baan in het landschap ; 10..19 zo ook, maar alleen. 20 nog eens, 21 terug naar de
       laatste poort, 22 stoppen, 23 ja en 24 nee tegen een vraag, 29 ander uiterlijk voor de poorten, 30 bij het bord en 31 bij de spelleider
       (minigame_signs), 32 half leven, 33 geel erbij, 34 van de baan af, 35 een save laden, 36 knoppen open of dicht, 37 dood, 38 stand van het
       slot, 39 twee wielen stamina, 40 + n : vlak voor poort n + 1, of bij boogschieten minigame_archery::DebugCommand(n). Zet minigames=1 zelf aan. */
    bool DebugCommand(int code);
#endif

}
