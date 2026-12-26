// Spelerstabel van de mod (players.hpp) : g++ -std=c++20 tools/test_players.cpp -o test && ./test
#include "../plugin/overlay/source/program/players.hpp"

#include <cstdio>

using namespace coop::players;

static int s_Failed = 0;
static void Check(const char* what, bool ok) {
    std::printf("%s %s\n", ok ? "OK   " : "FOUT ", what);
    s_Failed += !ok;
}

int main() {
    static Table t;
    Info info;
    Spot spot;
    Life life;
    const float pos[3] = { 1, 2, 3 };
    Check("leeg", t.Count() == 0 && !t.Find(1, info) && t.NumberOf(1) == 0 && t.Own() == 0);
    Check("nieuwe speler", t.Seat(5, 2, "4161", 100) && !t.Seat(5, 2, "4162", 100) && t.Count() == 1);
    Check("nummer en naam", t.Find(5, info) && info.m_Number == 2 && std::strcmp(info.m_Nick, "4162") == 0);
    t.SetSpot(5, pos, 0.5f, -1, "MainField", 1000);
    t.SetLife(5, 7, 12, 1000);
    Check("voor het eerst gezien : een keer", t.FirstSeen(5) && !t.FirstSeen(5) && t.Seen(5) && !t.Seen(6) && !t.FirstSeen(6));
    Check("op nummer te vinden", t.Has(2) && !t.Has(0) && !t.Has(3) && t.Joins() == 1);
    int slot = -1;
    for (int i = 0; i < Max; i++)
        if (t.At(i, info))
            slot = i;
    Check("plek in dezelfde scene", t.SpotAt(slot, "MainField", 1500, spot) && spot.m_Pos[2] == 3 && spot.m_Forward[1] == -1);
    Check("andere scene telt niet, tenzij gevraagd", !t.SpotAt(slot, "CDungeon/Dungeon001", 1500, spot) && t.SpotAt(slot, nullptr, 1500, spot));
    Check("oude plek telt niet", !t.SpotAt(slot, "MainField", 1000 + SpotLifetimeMs, spot));
    Check("leven", t.LifeAt(slot, 1500, life) && life.m_Life == 7 && !t.LifeAt(slot, 1000 + LifeLifetimeMs, life));
    Check("weg", t.Gone(5) && !t.Gone(5) && t.Count() == 0 && !t.SpotAt(slot, nullptr, 1500, spot));
    t.Seat(6, 3, "-", 2000);
    Check("een nieuwe is nog niet gezien", !t.Seen(6) && t.Joins() == 2);
    Check("een ander in hetzelfde vak krijgt de oude plek niet", !t.SpotAt(slot, nullptr, 1500, spot) && !t.LifeAt(slot, 1500, life));

    // Vier anderen : de vierde past er niet bij zolang de rest er is.
    t.Seat(7, 2, "41", 2000), t.Seat(8, 4, "42", 2000);
    Check("een voor een langs op nummer", t.Next(0) == 7 && t.Next(7) == 6 && t.Next(6) == 8 && t.Next(8) == 7 && t.Next(99) == 7);
    Check("vol", t.Count() == 3 && !t.Seat(9, 5, "43", 900000) && !t.Find(9, info));
    t.Clear();
    t.SetOwn(2);
    // Oudere relay : geen SEAT, alleen MTX en NICK. Wie lang stil is maakt plaats.
    for (int id = 1; id <= 3; id++)
        t.SetSpot(id, pos, 0, 1, "MainField", 1000u * static_cast<unsigned>(id));
    t.SetSpot(4, pos, 0, 1, "MainField", 4000);
    Check("zonder SEAT : vol blijft vol zolang iedereen iets stuurt", !t.Find(4, info));
    t.SetSpot(4, pos, 0, 1, "MainField", 1500 + SilentMs);
    Check("zonder SEAT : de stilste maakt plaats", t.Find(4, info) && !t.Find(1, info) && t.Find(2, info) && info.m_Number == 0);
    t.Clear();
    Check("verbinding weg", t.Count() == 0 && t.Own() == 0);
    Check("id 0 bestaat niet", !t.Seat(0, 1, "41", 1) && t.Count() == 0);

    // Rijen : met een partner altijd rij 0, met meer ieder zijn eigen, en wie weg is maakt plaats.
    static Rows rows;
    Check("rij : een partner is rij 0, ook met een nieuw nummer", rows.Of(5, false, t) == 0 && rows.Of(9, false, t) == 0 && rows.Owner(0) == 9
          && rows.Owner(1) == 0);
    t.Seat(9, 2, "-", 1), t.Seat(10, 3, "-", 1);
    Check("rij : een derde krijgt een eigen rij, de eerste houdt de zijne", rows.Of(10, true, t) == 1 && rows.Of(9, true, t) == 0);
    t.Seat(11, 4, "-", 1);
    Check("rij : drie anderen passen", rows.Of(11, true, t) == 2 && rows.Of(10, true, t) == 1);
    Check("rij : wie niet in de tabel staat krijgt er geen", rows.Of(12, true, t) == -1 && rows.Of(0, true, t) == -1);
    t.Gone(9);
    t.Seat(13, 2, "-", 1);
    Check("rij : wie weg is maakt plaats, de rest blijft staan", rows.Of(13, true, t) == 0 && rows.Of(10, true, t) == 1 && rows.Of(11, true, t) == 2);
    t.Gone(13), t.Gone(11);
    Check("rij : de overgebleven partner houdt zijn rij", rows.Of(10, false, t) == 1 && rows.Owner(1) == 10);
    rows.Clear();
    Check("rij : verbinding weg", rows.Owner(0) == 0 && rows.Owner(1) == 0 && rows.Owner(2) == 0);
    t.Clear();

    // Wie leidt : g_Table, zelfde scene, vers.
    Check("leiden : met een partner altijd hij", LowestHere(7, "MainField", 1000) == 7);
    g_Table.SetSpot(8, pos, 0, 1, "MainField", 1000), g_Table.SetSpot(3, pos, 0, 1, "CDungeon/Dungeon001", 1000);
    g_Table.SetSpot(6, pos, 0, 1, "MainField", 1000);
    Check("leiden : laagste nummer in deze scene", LowestHere(8, "MainField", 1500) == 6 && LowestHere(8, "CDungeon/Dungeon001", 1500) == 3);
    Check("leiden : niemand hier of te oud", LowestHere(8, "Anders", 1500) == 0 && LowestHere(8, "MainField", 1000 + SpotLifetimeMs) == 0);
    static_assert(ColorOf(1) == 0x4a9eff && ColorOf(4) == Colors[3] && ColorOf(0) == NoColor && ColorOf(5) == NoColor);
    std::printf(s_Failed ? "%d FOUT\n" : "alles goed\n", s_Failed);
    return s_Failed != 0;
}
