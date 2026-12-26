/* Samen spelen (minigame_together.hpp), zonder spel : zig c++ -std=c++23 -I plugin/overlay/source/program tools/test_minigame_together.cpp */
#include "../plugin/overlay/source/program/minigame_together.hpp"

#include <cstdio>
#include <initializer_list>

using namespace coop::minigame_together;
using coop::minigame_rules::Rank;

static int s_Bad = 0;
#define CHECK(x) do { if (!(x)) { s_Bad++; std::printf("FOUT regel %d : %s\n", __LINE__, #x); } } while (0)

static Status Say(Phase phase, int gate, std::uint32_t ms, int round = 1) {
    Status s;
    s.m_Run = 7; s.m_Round = round; s.m_Phase = phase; s.m_Gate = gate; s.m_Ms = ms;
    return s;
}

int main() {
    CHECK(FasterClimb("Armor_014_Head") && FasterClimb("Armor_086_Lower") && FasterClimb("Armor_177_Head_B") && !FasterClimb("Armor_001_Upper") && !FasterClimb("Armor_140_Lower"));
    /* Startmoment van de server. */
    {
        Go go;
        CHECK(ReadGo("MGO 4000000000 2 5000", 1000, go) && go.m_Run == 4000000000u && go.m_Round == 2 && go.m_At == 6000);
        for (const char* bad : { "MGO 0 1 5000", "MGO 7 0 5000", "MGO 7 1", "MGO 7 1 5000 3", "MGO 7 1 99999", "MGO -", "MGOX 7 1 5" })
            CHECK(!ReadGo(bad, 1000, go));
    }
    /* Vier spelers : een binnen, een valt weg, een geeft op na zijn finish. */
    {
        Standing s;
        s.Hear(2, Say(Phase::Ready, 0, 0), 1, 100);
        CHECK(s.Racing() == 0);                       /* pas in de race als er gestart is */
        for (int id : { 2, 3, 4 })
            s.Hear(id, Say(Phase::Go, 0, 0), 1, 200);
        CHECK(s.Racing() == 3 && !s.First());
        s.Hear(5, Say(Phase::Go, 0, 0), 1, 200);       /* een vijfde past er niet bij */
        CHECK(s.Racing() == 3);
        s.Hear(2, Say(Phase::Done, 7, 41000), 1, 50000);
        CHECK(s.Racing() == 2 && s.First() && !s.Late(50000 + LastMs - 1) && s.Late(50000 + LastMs));
        s.Hear(2, Say(Phase::Gone, 7, 41000), 1, 51000);
        s.Hear(3, Say(Phase::Playing, 4, 30000), 1, 51000);
        s.Lost(3);
        CHECK(s.Racing() == 1);
        s.Hear(6, Say(Phase::Playing, 4, 51000), 1, 51500);  /* na opnieuw verbinden heeft hij een ander nummer : op zijn oude plek */
        CHECK(s.Racing() == 2 && s.At(1).m_Id == 6);
        s.Hear(6, Say(Phase::Gone, 4, 51000), 1, 51600);
        s.Hear(3, Say(Phase::Playing, 5, 52000), 1, 52000);  /* zijn verbinding is terug */
        CHECK(s.Racing() == 2);
        s.Hear(3, Say(Phase::Gone, 5, 53000), 1, 53000);
        s.Hear(4, Say(Phase::Done, 7, 60000), 1, 70000);
        CHECK(s.Racing() == 0);
        s.Hear(4, Say(Phase::Coming, 0, 0, 2), 1, 71000);    /* al aan de volgende ronde : zijn uitslag blijft */
        s.Lost(4);
        Line lines[4];
        lines[0] = { 0, 0, 45000, 7, true, false };
        CHECK(s.Add(lines, 1) == 4);
        Rank(lines, 4);
        CHECK(lines[0].m_Id == 2 && lines[0].m_Place == 1 && !lines[0].m_Gone);
        CHECK(lines[1].m_Id == 0 && lines[1].m_Place == 2 && lines[2].m_Id == 4 && lines[2].m_Place == 3);
        CHECK(lines[3].m_Id == 3 && lines[3].m_Place == 0 && lines[3].m_Gone);
    }
    /* Zonder tijd binnen (te laat) is geen eerste ; opnieuw beginnen midden in de race telt als gestopt. */
    {
        Standing s;
        s.Hear(2, Say(Phase::Go, 0, 0), 1, 1);
        s.Hear(3, Say(Phase::Go, 0, 0), 1, 1);
        s.Hear(2, Say(Phase::Done, 3, 0), 1, 10);
        CHECK(!s.First() && !s.Late(1000000) && s.Racing() == 1);
        s.Hear(3, Say(Phase::Coming, 0, 0, 2), 1, 20);
        CHECK(s.Racing() == 0 && s.At(1).m_Gone);
        s.Clear();
        CHECK(s.At(0).m_Id == 0 && s.Racing() == 0);
        s.Lost(0);
        CHECK(!s.At(0).m_Gone);
    }
    std::printf("samen spelen : %s\n", s_Bad == 0 ? "alles goed" : "FOUT");
    return s_Bad != 0;
}
