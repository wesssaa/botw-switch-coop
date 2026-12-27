/* Regels van de launcher over knopplaatjes (icon_rules.hpp). Alleen compileren :
   aarch64-none-elf-g++ -std=gnu++23 -Wall -Werror -fsyntax-only tools/test_icon_rules.cpp */
#include "../plugin/overlay/source/program/icon_rules.hpp"

using namespace coop::icon_rules;

constexpr bool Parse(const char* line, State& state) { return ParseLine(line, line + coop::icon_draw::Length(line), state); }
constexpr int Slot(const char* name) { return Find(name, coop::icon_draw::Length(name)); }

constexpr bool Pad() {
    State s;
    if (!Parse("I pad A=rrB B=rdA L=s-LB P=r-@menu", s) || !s.m_Pad.m_Known || s.m_Keys.m_Known)
        return false;
    const auto& a = s.m_Pad;
    return a.m_Icons[Slot("A")] == Icon { Frame::Round, "B" } && a.m_Places[Slot("A")] == 'r' && a.m_Places[Slot("B")] == 'd'
        && a.m_Icons[Slot("L")] == Icon { Frame::Shoulder, "LB" } && a.m_Places[Slot("L")] == '\0' && a.m_Icons[Slot("P")] == Icon { Frame::Round, "@menu" }
        && a.m_Icons[Slot("X")].m_Frame == Frame::None;
}
static_assert(Pad());
/* Leeg : alles zoals het spel het tekent. Een nieuwe regel vervangt de vorige helemaal. */
constexpr bool Empty() {
    State s;
    return Parse("I kb A=k-E Y=m-@ml\r", s) && s.m_Keys.m_Icons[Slot("Y")] == Icon { Frame::Mouse, "@ml" } && Parse("I kb", s) && s.m_Keys.m_Known
        && s.m_Keys.m_Icons[Slot("A")].m_Frame == Frame::None && s.m_Keys.m_Icons[Slot("Y")].m_Frame == Frame::None;
}
static_assert(Empty());
/* Onbekende regels tellen niet, onbekende of kapotte namen ook niet, en de rest van de regel blijft gelden. */
constexpr bool Strange() {
    State s;
    if (Parse("K E Q", s) || Parse("M 1 2", s) || Parse("I", s) || Parse("I padje A=rrB", s) || Parse("I toets A=rrB", s) || Parse("", s) || Parse("T 2", s) || Parse("T", s))
        return false;
    if (s.m_Pad.m_Known || s.m_Keys.m_Known || !Parse("I pad ZZ=rrB A=rrB A B= X=r Y=rr X=rr@iets R=rrABCDEFGHIJ B=qdA  L=s-L1 =rrA", s))
        return false;
    int known = 0;
    for (const auto& icon : s.m_Pad.m_Icons)
        known += icon.m_Frame != Frame::None;
    return known == 2 && s.m_Pad.m_Icons[Slot("L")] == Icon { Frame::Shoulder, "L1" } && Parse("T 1", s) && s.m_Down && Parse("T 0", s) && !s.m_Down;
}
static_assert(Strange());

/* Elk teken en elk groot plaatje hoort bij hooguit een naam. */
constexpr bool Unique() {
    for (int i = 0; i < Count; i++)
        for (int j = 0; j < i; j++)
            if ((Names[i].m_Cells[0] >= 0 && Names[i].m_Cells[0] == Names[j].m_Cells[0]) || (Names[i].m_Big >= 0 && Names[i].m_Big == Names[j].m_Big) || Slot(Names[i].m_Name) != i)
                return false;
    return Count == 42;
}
static_assert(Unique());

/* Omhoog en omlaag stonden verwisseld (27-12-2026) : e052 is vooruit bij het paard en e050 remmen, e060 zijn de runes. */
constexpr int CellOf(const char* name) { return Names[Slot(name)].m_Cells[0]; }
static_assert(CellOf("LSu") == 15 && CellOf("LSd") == 13 && CellOf("RSu") == 16 && CellOf("RSd") == 14 && CellOf("Du") == 28 && CellOf("Dd") == 29);

/* Zijknoppen en plekken op het toetsenbord. */
constexpr bool Sides() {
    State s;
    const auto scan = [&](const char* name) { return static_cast<int>(s.m_Keys.m_Scans[Slot(name)]); };
    if (Parse("P A=18", s) || !Parse("I kb A=k-E ZL=k-Q ZL2=m-@m4 L=k-F L2=m-@m5 R2=k-R B2=m-@ml X=m-@m4", s) || !Parse("P A=18 ZL=16 M=285 X= Y=1a R=9999 ZZ=3 L=33 \r", s))
        return false;
    const Set first = s.m_Keys;
    bool ok = first.m_Icons[Slot("ZL")] == Icon { Frame::Key, "Q" } && first.m_Sides[Slot("ZL")] == '4' && first.m_Sides[Slot("L")] == '5' && first.m_Sides[Slot("R")] == 0
        && first.m_Icons[Slot("R")] == Icon {} && first.m_Sides[Slot("B")] == 0 && first.m_Sides[Slot("X")] == 0 && scan("A") == 18 && scan("ZL") == 16 && scan("M") == 285
        && scan("X") == 0 && scan("Y") == 0 && scan("R") == 0 && scan("L") == 33;
    /* Elke seconde komt alles opnieuw : daarbij verandert er tussendoor niets, ook niet voor de P er is. */
    ok = ok && Parse("T 0", s) && s.m_Keys == first && Parse("I pad A=rrB", s) && Parse("I kb A=k-E ZL=k-Q ZL2=m-@m4 L=k-F L2=m-@m5 R2=k-R B2=m-@ml X=m-@m4", s) && s.m_Keys == first
        && s.m_Pad.m_Known && Parse("P A=18 ZL=16 M=285 L=33", s) && s.m_Keys == first && s.m_Pad.m_Known && Parse("T 1", s) && s.m_Keys == first;
    /* Een andere toets, en daarna geen enkele meer. */
    ok = ok && Parse("I kb A=k-R", s) && Parse("P A=19", s) && Parse("T 0", s) && scan("A") == 19 && scan("ZL") == 0;
    return ok && Parse("I kb A=m-@ml", s) && Parse("T 0", s) && scan("A") == 0;
}
static_assert(Sides());

/* Ligging van de beeldpunten, dezelfde getallen als gob_addr in build_coop_layout.py. */
static_assert(BigAddress(0, 0) == 0 && BigAddress(1, 0) == 1 && BigAddress(0, 1) == 16 && BigAddress(16, 0) == 32 && BigAddress(32, 0) == 256 && BigAddress(0, 2) == 64
    && BigAddress(0, 8) == 512);
constexpr bool Inside() {
    for (int y = 0; y < BigSize; y += 47)
        for (int x = 0; x < BigSize; x++)
            if (BigAddress(x, y) >= static_cast<unsigned>(BigBytes))
                return false;
    for (int y = 0; y < SheetH / 4; y++)
        if (SheetAddress(63, y) > static_cast<unsigned>(SheetBytes - 8) || SheetAddress(0, y) % 8 != 0)
            return false;
    for (int cell = 0; cell < 50; cell++)
        if (const auto at = CellPlace(cell); at.m_X < 1 || at.m_X + Cell > SheetW || at.m_Y < 1 || at.m_Y + Cell > SheetH)
            return false;
    return SheetAddress(0, 128) == 128 * 8 * 64;
}
static_assert(Inside());

/* BC4 heen en terug : wit en zwart precies, de rest hooguit een halve stap ernaast. */
constexpr bool Blocks() {
    for (int k = 0; k < 40; k++) {
        std::uint8_t in[16] = {}, block[8] = {}, out[16] = {};
        int high = 0, low = 255;
        for (int i = 0; i < 16; i++) {
            in[i] = static_cast<std::uint8_t>(k == 0 ? 0 : k == 1 ? 255 : (i * 37 * k + k * k * 11) % (6 * k + 2));
            high = in[i] > high ? in[i] : high;
            low = in[i] < low ? in[i] : low;
        }
        EncodeBlock(in, block);
        DecodeBlock(block, out);
        for (int i = 0; i < 16; i++)
            if (const int off = in[i] - out[i]; off * 14 > high - low + 14 || -off * 14 > high - low + 14 || (in[i] == high && off != 0) || (in[i] == low && off != 0))
                return false;
    }
    return true;
}
static_assert(Blocks());

/* I-regels na een T beginnen opnieuw : wie zijn toetsenbord weghaalt, houdt geen oude toetsen. */
constexpr bool Groups() {
    State s;
    return Parse("I kb A=k-E", s) && Parse("I pad A=rrB", s) && s.m_Keys.m_Known && s.m_Pad.m_Known && Parse("T 0", s) && s.m_Keys.m_Known
        && Parse("I pad A=rdA", s) && !s.m_Keys.m_Known && s.m_Pad.m_Known;
}
static_assert(Groups());

/* Toetsenbord of controller : de laatste telt, ook als een toets net iets eerder of later gemeld wordt. */
constexpr bool Switching() {
    State s;
    if (!Parse("I kb A=k-E", s) || !Parse("I pad A=rrB", s))
        return false;
    Active a;
    const auto keys = [&] { return &Wanted(s, a) == &s.m_Keys; };
    bool ok = keys();
    a.Press(1000);            /* het spel ziet de toets eerder dan de launcher hem meldt */
    a.Look(1040);
    a.Key(1050);
    a.Look(1300);
    ok = ok && keys();
    a.Press(1100);            /* en laat hem later los */
    a.Look(5000);
    ok = ok && keys();
    a.Press(6000);            /* een tik op de controller */
    a.Look(6100);
    ok = ok && keys();
    a.Look(6150);
    ok = ok && !keys();
    a.Key(7000);
    ok = ok && keys();
    State pad, none;
    return ok && Parse("I pad A=rrB", pad) && &Wanted(pad, Active {}) == &pad.m_Pad && !Wanted(none, Active {}).m_Known;
}
static_assert(Switching());

/* Ryujinx geeft een toets ook als knop door. Lang vasthouden (lopen) en dan loslaten is geen druk van een controller ; een echte druk daarna wel. */
constexpr bool LongKey() {
    State s;
    if (!Parse("I kb A=k-E", s) || !Parse("I pad A=rrB", s))
        return false;
    Active a;
    const auto keys = [&] { return &Wanted(s, a) == &s.m_Keys; };
    bool ok = true;
    std::uint64_t pressed = 0, now = 1000;
    for (int turn = 0; turn < 3; turn++) {
        for (const auto end = now + 3000; now < end; now += 20)
            a.Step(true, pressed = now, now);
        pressed = now + 30;       /* het spel ziet het loslaten iets later */
        for (const auto end = now + 2000; now < end; now += 20) {
            a.Step(false, pressed < now ? pressed : now, now);
            ok = ok && keys();
        }
    }
    a.Step(false, now, now);      /* nu echt de controller */
    a.Step(false, now, now + 160);
    return ok && !keys();
}
static_assert(LongKey());

/* Alleen toetsenbord en muis, zonder controller : vanaf de eerste regel de toetsen, ook als er nog niets is ingedrukt. Letterlijk wat de
   launcher stuurt ; hij herhaalt het elke seconde, en dat verandert niets. */
constexpr const char* KeysOnly = "I kb A=k-E B=k-@space X=k-F Y=m-@ml L=k-Q R=k-R ZL=k-@shift ZR=m-@mr P=k-ESC M=k-M LS=k-WASD LSu=k-W LSp=k-C RS=m-@mouse RSp=m-@mm Du=k-1 Dd=k-2 Dl=k-3 Dr=k-4";
constexpr bool FromTheStart() {
    State s;
    Active a;
    bool ok = !Wanted(s, a).m_Known;
    const auto keys = [&] { return &Wanted(s, a) == &s.m_Keys && Wanted(s, a).m_Icons[0] == Icon { Frame::Key, "E" }; };
    ok = ok && Parse(KeysOnly, s) && keys() && Parse("T 0", s) && keys();
    a.Look(100);
    a.Press(3000);            /* de druk op een toets die het spel als knop ziet */
    a.Look(4000);
    ok = ok && keys();
    const Set before = s.m_Keys;
    ok = ok && Parse(KeysOnly, s) && Parse("T 0", s) && keys() && s.m_Keys == before;
    /* eerst een controller en dan alleen het toetsenbord, zoals in de proef */
    State other;
    ok = ok && Parse("I pad", other) && Parse("T 0", other) && Parse(KeysOnly, other) && Parse("T 0", other) && &Wanted(other, a) == &other.m_Keys;
    int own = 0;
    for (const auto& icon : s.m_Keys.m_Icons)
        own += icon.m_Frame != Frame::None;
    return ok && own == 19;
}
static_assert(FromTheStart());

/* De ruit : plek van de grote knop en de letters eromheen. */
constexpr Diamond Shape(const char* line) {
    State s;
    Parse(line, s);
    return DiamondOf(s.m_Pad.m_Known ? s.m_Pad : s.m_Keys);
}
static_assert(Shape("I pad") == Diamond {} && DiamondOf(Set {}) == Diamond {});
static_assert(Shape("I pad A=rrB B=rdA X=ruY Y=rlX") == Diamond { { 'r', 'd', 'u', 'l' }, { 'B', 'A', 'Y', 'X' } });
static_assert(Shape("I pad A=rdA B=rrB X=rlX Y=ruY") == Diamond { { 'd', 'r', 'l', 'u' }, { 'B', 'A', 'Y', 'X' } });
static_assert(Shape("I pad A=rdB B=rrA") == Diamond { { 'd', 'r', 'u', 'l' }, { 'A', 'B', 'X', 'Y' } });
static_assert(Shape("I pad A=rr@circle B=rd@cross X=ru@tri Y=rl@square") == Diamond { { 'r', 'd', 'u', 'l' }, { 2, 3, 1, 4 } });
static_assert(WideOf(1) == u'\u25b3' && WideOf(2) == u'\u25cb' && WideOf(3) == u'\u00d7' && WideOf(4) == u'\u25a1' && WideOf('A') == u'A' && LetterOf("@menu") == 0
    && LetterOf("LB") == 0 && LetterOf("Y") == 'Y');
static_assert(Shape("I pad A=s-R1 B=rdA X=ruY Y=rlX") == Diamond { { '-', 'd', 'u', 'l' }, { 0, 'A', 'Y', 'X' } });
static_assert(Shape("I kb A=k-E B=k-@shift X=k-@space Y=m-@ml") == Diamond { { '-', '-', '-', '-' }, { 0, 0, 0, 0 } });

/* De regels van tools/icoonproef.sh, letterlijk. */
constexpr int Count10(const char* line) {
    State s;
    int n = 0;
    if (Parse(line, s))
        for (const auto& icon : s.m_Pad.m_Icons)
            n += icon.m_Frame != Frame::None;
    return n;
}
static_assert(Count10("I pad A=rr@circle B=rd@cross X=ru@tri Y=rl@square L=s-L1 R=s-R1 ZL=s-L2 ZR=s-R2 P=r-@menu M=r-@share") == 10);
static_assert(Count10("I pad  A=rr@circle  B=rd@cross \r") == 2);

/* De rechterstick in een menu : de muis schuift daar de keuze op. */
constexpr Icon At(const Set& set, const char* name) {
    int length = 0;
    while (name[length] != '\0')
        length++;
    return set.m_Icons[Find(name, length)];
}
constexpr Set InPlace(const char* line, Place place) {
    State s;
    Parse(line, s);
    return InMenu(s.m_Keys, place);
}
constexpr const char* MouseKeys = "I kb A=k-E RS=m-@mouse RSu=m-@mouse RSh=m-@mouse RSv=m-@mouse RSp=m-@mm MRSh=k-NUM46 MRSv=k-NUM85";
constexpr Icon Wheel { Frame::Mouse, "@mm" }, Look { Frame::Mouse, "@mouse" };
static_assert(At(InPlace(MouseKeys, Place::Play), "RS") == Look && At(InPlace(MouseKeys, Place::Play), "RSh") == Look);
/* In elk menu staan de muisknoppen naast A en B in de hulpbalk, bij spelen niet ; zit A zelf op de muis, dan is het teken al goed. */
static_assert(At(InPlace(MouseKeys, Place::System), "MA") == Icon { Frame::Key, "E" } && At(InPlace(MouseKeys, Place::Map), "MA") == Icon { Frame::Key, "E" }
    && At(InPlace(MouseKeys, Place::Play), "MA") == Icon {} && At(InPlace(MouseKeys, Place::System), "MB") == Icon {} && At(InPlace(MouseKeys, Place::System), "RS") == Look);
static_assert(At(InPlace("I kb A=m-@ml B=k-@shift RS=m-@mouse", Place::Bag), "MA") == Icon {} && At(InPlace("I kb A=m-@ml B=k-@shift RS=m-@mouse", Place::Bag), "MB") == Icon { Frame::Key, "@shift" }
    && At(InPlace("I kb A=k-E RS=k-IJKL", Place::Bag), "MA") == Icon {});
/* Zit terug zelf op een muisknop, dan krijgt alleen kiezen een muisje erbij ; anders stond er een pijl in de balk. */
static_assert(PairMask(InPlace("I kb A=k-E B=m-@mr RS=m-@mouse", Place::Map)) == 1 && PairMask(InPlace("I kb A=k-E B=k-@shift RS=m-@mouse", Place::Map)) == 3
    && PairMask(InPlace("I kb A=m-@ml B=k-@shift RS=m-@mouse", Place::Map)) == 2 && PairMask(InPlace(MouseKeys, Place::Play)) == 0);
/* Tas : het wiel is de categorie, Link draaien is een toets. */
static_assert(At(InPlace(MouseKeys, Place::Bag), "RS") == Wheel && At(InPlace(MouseKeys, Place::Bag), "RSh") == Icon { Frame::Key, "NUM46" });
static_assert(At(InPlace(MouseKeys, Place::Bag), "RSv") == Icon { Frame::Key, "NUM85" } && At(InPlace(MouseKeys, Place::Bag), "RSu") == Icon {}
    && At(InPlace(MouseKeys, Place::Bag), "RSp") == Wheel && At(InPlace(MouseKeys, Place::Bag), "A") == Icon { Frame::Key, "E" });
/* Kaart : het wiel zoomt. */
static_assert(At(InPlace(MouseKeys, Place::Map), "RSv") == Wheel && At(InPlace(MouseKeys, Place::Map), "RSu") == Wheel
    && At(InPlace(MouseKeys, Place::Map), "RSh") == Icon { Frame::Key, "NUM46" });
/* Zonder muis verandert er niets, en een oudere launcher stuurt geen MRS : dan het teken van het spel. */
static_assert(InPlace("I kb RS=k-IJKL RSv=k-IK", Place::Map) == InPlace("I kb RS=k-IJKL RSv=k-IK", Place::Play));
static_assert(At(InPlace("I kb RS=m-@mouse RSh=m-@mouse", Place::Bag), "RSh") == Icon {} && Drawable(Icon { Frame::Key, "1/4" }));

static_assert(OnSystem({ true, true, -1300.0f }, { true, true, 0.0f }) && !OnSystem({ true, true, 0.0f }, { true, true, 1300.0f }));
static_assert(!OnSystem({ true, true, 0.0f }, { true, true, 0.0f }) && OnSystem({ true, false, 0.0f }, { true, true, 0.0f }));
static_assert(!OnSystem({}, { true, true, 0.0f }) && !OnSystem({ true, true, 1300.0f }, { true, false, 0.0f }));

/* Een situatie met eigen toetsen (motor, paard) : dezelfde regels met S en het nummer ervoor. */
constexpr bool Feed(Book& book, const char* line) { return book.Parse(line, line + coop::icon_draw::Length(line)); }
using coop::situation::Kind;
constexpr bool Situations() {
    Book b;
    if (!Feed(b, "I kb A=k-E B=k-@shift LSu=k-W RS=m-@mouse") || !Feed(b, "P A=18 LSu=17") || !Feed(b, "S1 I kb A=k-W B=k-S LSu=k-E RS=m-@mouse") || !Feed(b, "S1 P A=17 LSu=18") || !Feed(b, "T 1"))
        return false;
    const auto& bike = b.For(Kind::Motor);
    if (!(At(bike, "A") == Icon { Frame::Key, "W" }) || bike.m_Scans[Slot("A")] != 17 || bike.m_Scans[Slot("LSu")] != 18 || !(At(b.For(Kind::Normal), "A") == Icon { Frame::Key, "E" })
        || &b.For(Kind::Horse) != &b.m_Main.m_Keys || !b.m_Main.m_Down || b.m_Main.m_Keys.m_Scans[Slot("A")] != 18)
        return false;
    /* Op Systeem de toetsen van het rijden, in de hulpbalk de gewone. */
    const Set page = WhileRiding(bike, InMenu(b.m_Main.m_Keys, Place::System));
    if (!(At(page, "A") == Icon { Frame::Key, "W" }) || !(At(page, "MA") == Icon { Frame::Key, "E" }) || !(At(page, "MB") == Icon { Frame::Key, "@shift" }))
        return false;
    /* Dezelfde regels elke seconde : er verandert niets. Zonder S : dan is er geen eigen indeling meer. */
    const Set before = bike;
    Feed(b, "T 0"); Feed(b, "I kb A=k-E"); Feed(b, "P A=18"); Feed(b, "S1 I kb A=k-W B=k-S LSu=k-E RS=m-@mouse"); Feed(b, "S1 P A=17 LSu=18"); Feed(b, "T 0"); Feed(b, "T 1");
    if (!(b.For(Kind::Motor) == before))
        return false;
    Feed(b, "I kb A=k-E"); Feed(b, "P A=18"); Feed(b, "T 0");
    return &b.For(Kind::Motor) == &b.m_Main.m_Keys && !Feed(b, "S0 I kb A=k-W") && !Feed(b, "S9 I kb A=k-W") && !Feed(b, "S1 T 1") && !Feed(b, "S1 ") && !Feed(b, "S1 K E Q");
}
static_assert(Situations());
/* Een mod van voor de situaties : slaat S over, en de rest blijft goed. */
constexpr bool OldMod() {
    State s;
    return Parse("I kb A=k-E", s) && Parse("P A=18", s) && !Parse("S1 I kb A=k-W", s) && !Parse("S1 P A=17", s) && Parse("T 1", s) && At(s.m_Keys, "A") == Icon { Frame::Key, "E" } && s.m_Keys.m_Scans[Slot("A")] == 18;
}
static_assert(OldMod());
