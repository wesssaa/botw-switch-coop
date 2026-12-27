/* Overzicht met toetsenbord en muis : elke tekst wijst naar de goede toets, niets kruist, ook met een eigen indeling (key_board.hpp).
   Alleen compileren, en hetzelfde met DEEL 2 tot en met 6 (lijnen leggen kost de compiler tijd, dus tegelijk draaien scheelt) :
   aarch64-none-elf-g++ -std=gnu++23 -Wall -Werror -fsyntax-only -fconstexpr-ops-limit=4000000000 -DDEEL=1 tools/test_key_board.cpp
   Met -DPROEF als gewoon programma op de pc : duizenden willekeurige indelingen. */
#ifndef DEEL
#define DEEL 0
#endif
#include "../plugin/overlay/source/program/key_board.hpp"

using namespace coop::key_board;
using coop::icon_rules::Names;
using coop::icon_rules::State;

constexpr Set Read(const char* keys, const char* scans = nullptr) {
    State s;
    coop::icon_rules::ParseLine(keys, keys + coop::icon_draw::Length(keys), s);
    if (scans != nullptr)
        coop::icon_rules::ParseLine(scans, scans + coop::icon_draw::Length(scans), s);
    return s.m_Keys;
}
#define MUIS " RS=m-@mouse RSu=m-@mouse RSd=m-@mouse RSl=m-@mouse RSr=m-@mouse"
constexpr const char* Usually = "I kb A=k-E B=k-@shift X=k-@space Y=m-@ml L=k-F R=k-R ZL=k-Q ZR=m-@mr P=k-@tab M=k-M LSu=k-W LSd=k-S LSl=k-A LSr=k-D LSp=k-C RSp=k-V Du=k-2 Dd=k-G Dl=k-1 "
    "Dr=k-4 BW=k-3 WR=k-T" MUIS;
constexpr const char* Codes = "P A=18 B=42 X=57 L=33 R=19 ZL=16 P=15 M=50 LSu=17 LSd=31 LSl=30 LSr=32 LSp=46 RSp=47 Du=3 Dd=34 Dl=2 Dr=5 BW=4 WR=20";
constexpr const char* Sided = "I kb A=k-E B=k-@shift X=k-@space Y=m-@ml L=k-F L2=m-@m5 R=k-R ZL=k-Q ZL2=m-@m4 ZR=m-@mr P=k-@tab M=k-M LSu=k-W LSd=k-S LSl=k-A LSr=k-D LSp=k-C RSp=k-V "
    "Du=k-2 Dd=k-G Dl=k-1 Dr=k-4 BW=k-3 WR=k-T" MUIS;
constexpr const char* OnlySides = "I kb A=k-E B=k-@shift X=k-@space Y=m-@ml L=m-@m5 R=k-R ZL=m-@m4 ZR=m-@mr P=k-@tab M=k-M LSu=k-W LSd=k-S LSl=k-A LSr=k-D LSp=k-C RSp=k-V Du=k-2 Dd=k-G "
    "Dl=k-1 Dr=k-4 BW=k-3 WR=k-T" MUIS;
constexpr const char* OnlyCodes = "P A=18 B=42 X=57 R=19 P=15 M=50 LSu=17 LSd=31 LSl=30 LSr=32 LSp=46 RSp=47 Du=3 Dd=34 Dl=2 Dr=5 BW=4 WR=20";
constexpr const char* Motor = "I kb A=k-W B=k-S X=k-@space Y=m-@ml L=k-F R=k-R ZL=k-Q ZR=m-@mr P=k-@tab M=k-M LSu=k-E LSd=k-@shift LSl=k-A LSr=k-D LSp=k-C RSp=k-V Du=k-2 Dd=k-G Dl=k-1 "
    "Dr=k-4 BW=k-3 WR=k-T" MUIS;
constexpr const char* MotorCodes = "P A=17 B=31 X=57 L=33 R=19 ZL=16 P=15 M=50 LSu=18 LSd=42 LSl=30 LSr=32 LSp=46 RSp=47 Du=3 Dd=34 Dl=2 Dr=5 BW=4 WR=20";
constexpr const char* Far = "I kb A=k-NUM5 B=k-NUM0 X=k-NUM+ Y=k-NUM- L=k-NUM7 R=k-NUM9 ZL=k-CTRL ZR=k-NUMEN P=k-ESC M=k-F1 LSu=k-@up LSd=k-@down LSl=k-@left LSr=k-@right LSp=k-PGDN "
    "RSu=k-I RSd=k-K RSl=k-J RSr=k-L RSp=k-O Du=k-F5 Dd=k-F6 Dl=k-F7 Dr=k-F8 BW=k-F9 WR=k-F10";
constexpr const char* FarCodes = "P A=76 B=82 X=78 Y=74 L=71 R=73 ZL=285 ZR=284 P=1 M=59 LSu=328 LSd=336 LSl=331 LSr=333 LSp=337 RSu=23 RSd=37 RSl=36 RSr=38 RSp=24 Du=63 Dd=64 Dl=65 Dr=66 "
    "BW=67 WR=68";

/* Alles wat het spel op deze bladzijde kan laten zien, met teksten van 8 tot 18 letters. */
constexpr Labels Everything(Stand stand, Tongue tongue = Tongue::English, bool bike = false) {
    Labels l;
    l.m_Stand = stand;
    l.m_Tongue = tongue;
    l.m_Bike = bike;
    l.m_Lines = stand == Stand::Seal ? 30 : 36;
    const Items items = ItemsOf(stand);
    for (int i = 0; i < items.m_Count; i++) {
        const char* pane = items.m_All[i].m_Pane;   /* het spel laat er van deze twee altijd een zien */
        if (Same(pane, "T_XB_00") || Same(pane, "T_BX_00") || Same(pane, "T_XB_01") || Same(pane, "T_BX_01") || Same(pane, "T_AX_00") || Same(pane, "T_BX_02"))
            continue;
        if (items.m_All[i].m_Names[0] == nullptr)
            continue;
        l.Add(i, items.m_All[i].m_Group || Say(items.m_All[i], tongue, bike) != nullptr ? 0.0f : 60.0f + static_cast<float>(i * 37 % 80));
    }
    return l;
}
constexpr void Lay(Plan& plan, const Set& set, const Labels& labels) {
    plan.Start(set, labels);
    while (!plan.Done())
        plan.Step(set);
}

struct Box {
    float m_Left, m_Top, m_Right, m_Bottom;
    constexpr bool Hits(const Box& o, float by) const { return m_Left < o.m_Right + by && m_Right > o.m_Left - by && m_Top < o.m_Bottom + by && m_Bottom > o.m_Top - by; }
};
constexpr Box BoxOf(const Rect& r) { return { r.m_X - r.m_W, r.m_Y - r.m_H, r.m_X + r.m_W, r.m_Y + r.m_H }; }
constexpr Box BoxOf(const Text& t) { return { t.m_X, t.m_Y - 8.0f, t.m_X + t.m_Wide, t.m_Y + 8.0f }; }

/* Waarom het niet goed is, 0 : alles klopt. Rekent niet na hoe Plan het deed, maar kijkt naar wat er komt te staan. */
constexpr int Wrong(const Plan& plan, const Set& set) {
    struct Piece {
        Box m_Box;
        int m_Label;
    };
    Piece pieces[Sheet::MaxLines] = {};
    int count = 0, bad = 0;
    plan.ForLines([&](Point a, Point b, int label) {
        if (count == Sheet::MaxLines || (a.m_X != b.m_X && a.m_Y != b.m_Y))
            bad = 1;   /* te veel, of schuin */
        else
            pieces[count++] = { { Min(a.m_X, b.m_X), Min(a.m_Y, b.m_Y), Max(a.m_X, b.m_X), Max(a.m_Y, b.m_Y) }, label };
    });
    if (bad != 0 || count > plan.m_Labels.m_Lines)
        return 1;
    for (int i = 0; i < count; i++) {
        for (int k = 0; k < i; k++)
            if (pieces[i].m_Label != pieces[k].m_Label && pieces[i].m_Box.Hits(pieces[k].m_Box, 2.5f))
                return 2;   /* twee lijnen raken elkaar */
        const Text& own = plan.m_Best[pieces[i].m_Label];
        const int target = plan.m_Routes[own.m_Route].m_Target;
        for (int c = 0; c < plan.m_Board.m_Count; c++)
            if (c != target && pieces[i].m_Box.Hits(BoxOf(plan.m_Board.m_Caps[c].m_At), 0.0f))
                return 3;   /* over een andere toets */
        for (int k = 0; k < plan.m_Labels.m_Count; k++)
            if (plan.m_Best[k].m_There && pieces[i].m_Box.Hits(BoxOf(plan.m_Best[k]), 2.0f))
                return 4;   /* door een tekst */
        if (target < MaxCaps && plan.m_Board.m_Mouse.m_W > 0.0f && pieces[i].m_Box.Hits(BoxOf(plan.m_Board.m_Mouse), 0.0f))
            return 5;
    }
    bool lit[MaxCaps] = {};
    for (int i = 0; i < plan.m_Labels.m_Count; i++) {
        const Text& text = plan.m_Best[i];
        const Item& item = plan.ItemOf(i);
        bool known = false;
        for (const char* name : item.m_Names)
            if (name != nullptr)
                if (const int slot = coop::icon_rules::Find(name, coop::icon_draw::Length(name)); set.m_Icons[slot].m_Frame != Frame::None) {
                    known = true;
                    if (const int target = plan.TargetOf(set, slot); target >= 0 && target < MaxCaps)
                        lit[target] = true;
                }
        if (known != text.m_There)
            return 6;   /* een knop zonder uitleg */
        if (!known)
            continue;
        if (text.m_Route < 0 && !text.m_Named && !item.m_Group)
            return 7;   /* tekst zonder lijn en zonder toets erbij */
        if (text.m_X < LeftEnd - 0.1f || text.m_X + text.m_Wide > RightEnd + 0.1f || text.m_Y < RowY(true, RowsAbove - 1) - 0.1f || text.m_Y > RowY(false, RowsBelow - 1) + 0.1f)
            return 8;   /* buiten de bladzijde */
        if (BoxOf(text).Hits(BoxOf(plan.m_Board.m_Plate), 0.0f))
            return 9;
        for (int k = 0; k < i; k++)
            if (plan.m_Best[k].m_There && BoxOf(text).Hits(BoxOf(plan.m_Best[k]), 2.0f))
                return 10;   /* twee teksten over elkaar */
    }
    for (int c = 0; c < plan.m_Board.m_Count; c++)
        if (lit[c] != (plan.m_Board.m_Caps[c].m_Use == Use::Lit))
            return 11;   /* een toets licht op zonder uitleg, of andersom */
    return 0;
}
constexpr bool Is(const Words& words, const char* text) {
    Words to;
    to.Add(text);
    return words == to;
}
/* Gaat de lijn van dit vak naar deze toets (scancode) ? */
constexpr bool Points(const Plan& plan, const char* pane, int scan) {
    for (int i = 0; i < plan.m_Labels.m_Count; i++)
        if (Same(plan.ItemOf(i).m_Pane, pane))
            return plan.m_Best[i].m_Route >= 0 && plan.m_Routes[plan.m_Best[i].m_Route].m_Target == plan.m_Board.Find(scan);
    return false;
}
constexpr int Without(const Plan& plan) {
    int n = 0;
    for (int i = 0; i < plan.m_Labels.m_Count; i++)
        n += plan.m_Best[i].m_There && plan.m_Best[i].m_Route < 0 && !plan.ItemOf(i).m_Group;
    return n;
}

#ifndef PROEF
#if DEEL == 1   /* te voet */
constexpr bool Foot() {
    Plan plan;
    const Set set = Read(Usually, Codes);
    Lay(plan, set, Everything(Stand::Foot));
    return Wrong(plan, set) == 0 && Without(plan) <= 1 && Points(plan, "T_R_02", 33) && Points(plan, "T_CrossKey_01", 34) && Points(plan, "T_CrossKey_02", 20)
        && Points(plan, "T_A_00", 18) && Points(plan, "T_X_00", 57) && Points(plan, "T_PlusMinus_00", 15) && plan.m_Board.m_PartUse[3] == Use::Blank;
}
static_assert(Foot());
#elif DEEL == 2   /* zijknoppen : ook op een toets, dan staat die ernaast ; of alleen daar, dan een lijn */
constexpr bool Sides(const char* keys, const char* codes) {
    Plan plan;
    const Set set = Read(keys, codes);
    Lay(plan, set, Everything(Stand::Foot, Tongue::Dutch));
    Scene scene;
    DrawBoard(scene, plan, set);
    return Wrong(plan, set) == 0 && Without(plan) <= 1 && !scene.m_Full && plan.m_Board.m_PartUse[3] == Use::Lit && plan.m_Board.m_PartUse[4] == Use::Lit;
}
static_assert(Sides(Sided, Codes) && Sides(OnlySides, OnlyCodes));
#elif DEEL == 3
constexpr bool Motorbike() {   /* de motor staat op de bladzijde van het paard : W gas, S remmen, E voorover, shift achterover, A en D sturen */
    Plan plan;
    const Set set = Read(Motor, MotorCodes);
    Lay(plan, set, Everything(Stand::Horse, Tongue::Dutch, true));
    return Wrong(plan, set) == 0 && Without(plan) == 0 && Points(plan, "T_A_01", 17) && Points(plan, "T_B_01", 31) && Points(plan, "T_Lstick_02", 18) && Points(plan, "T_Lstick_06", 42)
        && (Points(plan, "T_Lstick_03", 30) || Points(plan, "T_Lstick_03", 32));
}
static_assert(Motorbike());
#elif DEEL == 4   /* alles ergens anders, zonder muis : het past nog */
constexpr bool FarAway() {
    Plan plan;
    const Set set = Read(Far, FarCodes);
    Lay(plan, set, Everything(Stand::Foot));
    Scene scene;
    DrawBoard(scene, plan, set);
    return Wrong(plan, set) == 0 && !scene.m_Full && plan.m_Board.m_Mouse.m_W == 0.0f;
}
static_assert(FarAway());
#elif DEEL == 5   /* zandrob, en zonder regel P (dan is er alleen een muis en staat de toets bij de tekst) */
constexpr bool Seal() {
    Plan plan;
    const Set set = Read(Usually, Codes);
    Lay(plan, set, Everything(Stand::Seal));
    if (Wrong(plan, set) != 0 || Without(plan) != 0)
        return false;
    Lay(plan, Read("I kb A=k-E Y=m-@ml"), Everything(Stand::Foot));
    Labels none;
    Plan empty;
    Lay(empty, set, none);
    return Wrong(plan, Read("I kb A=k-E Y=m-@ml")) == 0 && Without(plan) == 0 && empty.m_RouteCount == 0;
}
static_assert(Seal());
#elif DEEL == 6
/* De zin over het wisselen, en wat er op de bladzijde komt. */
constexpr Words Group(const char* keys, Stand stand, bool dutch) {
    const Items items = ItemsOf(stand);
    for (int i = 0; i < items.m_Count; i++)
        if (items.m_All[i].m_Group)
            return OwnText(items.m_All[i], Read(keys), dutch ? Tongue::Dutch : Tongue::English, false);
    return {};
}
static_assert(Is(Group(Usually, Stand::Foot, true), "Wisselen: 1 schild, 2 rune, 3 boog, 4 wapen") && Is(Group(Usually, Stand::Foot, false), "Change: 1 shield, 2 rune, 3 bow, 4 weapon"));
static_assert(Is(Group(Motor, Stand::Horse, false), "Change: 1 shield, 3 bow, 4 weapon") && Is(Group(Usually, Stand::Seal, true), "Wisselen: 1 schild, 3 boog, 4 wapen"));
static_assert(Is(Group("I kb Dl=k-@space Dr=m-@m4", Stand::Foot, true), "Wisselen: spatie schild, muis 4 wapen") && Group("I kb A=k-E", Stand::Foot, true).m_Length == 0);
constexpr bool Longest() {   /* past in de ruimte die key_tips.cpp het tekstvak geeft */
    return Group("I kb Dl=m-@mr Du=k-@right BW=k-@down Dr=m-@mr", Stand::Foot, true).m_Length <= GroupRoom && Group("I kb Dl=m-@mr Du=k-@right BW=m-@mr Dr=m-@mr", Stand::Foot, false).m_Length <= GroupRoom;
}
static_assert(Longest());
/* Zelfde woorden als de launcher : geen twee toetsen met dezelfde tekst, elke regel hoort bij een vak, en alles past met de langste toetsnaam ervoor. */
constexpr bool Said() {
    for (const auto& to : Sayings) {
        bool there = false;
        for (int s = 0; s < Stands; s++)
            for (int i = 0; i < ItemsOf(static_cast<Stand>(s)).m_Count; i++)
                there |= Same(ItemsOf(static_cast<Stand>(s)).m_All[i].m_Pane, to.m_Pane);
        if (!there)
            return false;
    }
    Words front;
    AddName(front, Read("I kb A=m-@mr").m_Icons[coop::icon_rules::Find("A", 1)], true);
    for (int s = 0; s < Stands; s++)
        for (const Tongue tongue : { Tongue::Dutch, Tongue::English })
            for (const bool bike : { false, true }) {
                const Labels all = Everything(static_cast<Stand>(s), tongue, bike);
                const Items items = ItemsOf(all.m_Stand);
                for (int i = 0; i < all.m_Count; i++) {
                    const char* text = Say(items.m_All[all.m_All[i].m_Item], tongue, bike);
                    if (text == nullptr || text[0] == '\0')
                        continue;
                    if (coop::icon_draw::Length(text) + front.m_Length + 2 >= OwnRoom)
                        return false;
                    for (int k = 0; k < i; k++)
                        if (const char* other = Say(items.m_All[all.m_All[k].m_Item], tongue, bike); other != nullptr && Same(other, text))
                            return false;
                }
            }
    return true;
}
static_assert(Said());
constexpr const char* SayOf(Stand stand, const char* pane, Tongue tongue, bool bike) {
    for (int i = 0; i < ItemsOf(stand).m_Count; i++)
        if (Same(ItemsOf(stand).m_All[i].m_Pane, pane))
            return Say(ItemsOf(stand).m_All[i], tongue, bike);
    return nullptr;
}
static_assert(Same(SayOf(Stand::Horse, "T_CrossKey_04", Tongue::Dutch, true), "Claxon") && Same(SayOf(Stand::Horse, "T_CrossKey_04", Tongue::Dutch, false), "Fluiten")
    && Same(SayOf(Stand::Horse, "T_CrossKey_04", Tongue::Other, false), "Whistle"));
static_assert(SayOf(Stand::Horse, "T_R_01", Tongue::Dutch, false) == nullptr && SayOf(Stand::Horse, "T_A_01", Tongue::Other, false) == nullptr
    && Same(SayOf(Stand::Horse, "T_A_01", Tongue::Dutch, false), "Aansporen, sneller") && SayOf(Stand::Horse, "T_A_01", Tongue::Dutch, true) == nullptr);

constexpr bool Asian(char16_t c) {
    Words words;
    words.Add("Go ");
    words.Add(c);
    return words.Asian();
}
static_assert(Asian(u'\u53e3') && Asian(u'\u304f') && Asian(u'\u30a2') && !Asian(u'\u00e9') && !Asian(u'\ue044') && !Asian(u'\u0416') && !Asian(u'\uac00'));
/* Elk vak van het kruis hoort erbij, ook het derde dat het spel in onze talen nooit vult. */
constexpr bool Listed(Stand stand, const char* pane) {
    for (int i = 0; i < ItemsOf(stand).m_Count; i++)
        if (Same(ItemsOf(stand).m_All[i].m_Pane, pane))
            return true;
    return false;
}
static_assert(Listed(Stand::Foot, "T_CrossKey_02") && Listed(Stand::Horse, "T_CrossKey_05") && Listed(Stand::Seal, "T_CrossKey_08"));
constexpr bool OnPage() {
    Plan plan;
    const Set set = Read(OnlySides, OnlyCodes);
    Labels labels = Everything(Stand::Foot);
    labels.m_Lines = 24;   /* te weinig : dan staat de toets van de verrekijker bij de tekst */
    Lay(plan, set, labels);
    Sheet sheet;
    sheet.Fill(plan, set);
    bool scope = false;
    for (int i = 0; i < plan.m_Labels.m_Count; i++)
        if (sheet.m_Texts[i].m_Named)
            scope = Is(sheet.m_Texts[i].m_Front, "V: ") && Is(sheet.m_Texts[i].m_Own, "Scope");
    return Wrong(plan, set) == 0 && scope && sheet.m_LineCount <= 24 && sheet.m_LineCount > 15 && sheet.m_CenterX == plan.m_Board.m_CenterX;
}
static_assert(OnPage());
/* Een lijnstuk van het spel, 11 breed, komt van punt tot punt te liggen : ook in een gespiegelde ouder, en met elk ijkpunt. */
constexpr bool Lies(const Line& line, const Parent& parent, int anchor) {
    const Laid at = LayLine(line, parent, anchor, 11.0f);
    const float full = 11.0f * at.m_Scale, from = anchor == 0 ? -full / 2.0f : anchor == 1 ? 0.0f : -full, to = from + full;
    const bool up = at.m_Turn == 90.0f;
    const float ax = parent.m_X + parent.m_ScaleX * (at.m_X + (up ? 0.0f : from)), bx = parent.m_X + parent.m_ScaleX * (at.m_X + (up ? 0.0f : to));
    const float ay = -(parent.m_Y + parent.m_ScaleY * (at.m_Y + (up ? from : 0.0f))), by = -(parent.m_Y + parent.m_ScaleY * (at.m_Y + (up ? to : 0.0f)));
    const auto near = [](float a, float b) { return Abs(a - b) < 0.01f; };
    const float edge = 1.0f, wide = up ? 0.0f : edge, high = up ? edge : 0.0f;
    return near(Min(ax, bx), Min(line.m_From.m_X, line.m_To.m_X) - wide) && near(Max(ax, bx), Max(line.m_From.m_X, line.m_To.m_X) + wide)
        && near(Min(ay, by), Min(line.m_From.m_Y, line.m_To.m_Y) - high) && near(Max(ay, by), Max(line.m_From.m_Y, line.m_To.m_Y) + high);
}
constexpr bool AllLie() {
    for (int anchor = 0; anchor < 3; anchor++)
        for (const Parent& parent : { Parent {}, Parent { 123.0f, -27.0f, -1.0f, 1.0f } })
            for (const Line& line : { Line { { 10.0f, 20.0f }, { 10.0f, -80.0f } }, Line { { -30.0f, 5.0f }, { 44.0f, 5.0f } }, Line { { 44.0f, 5.0f }, { -30.0f, 5.0f } } })
                if (!Lies(line, parent, anchor))
                    return false;
    return true;
}
static_assert(AllLie());
#endif
#else
#include <cstdio>
#include <cstdlib>
int main(int count, char** args) {
    static Plan plan;
    static Scene scene;
    std::srand(count > 2 ? std::atoi(args[2]) : 1);
    int wrong[12] = {}, without[Labels::Room] = {}, full = 0, most = 0;
    const int all = count > 1 ? std::atoi(args[1]) : 1000;
    for (int n = 0; n < all; n++) {
        Set set = Read(std::rand() % 2 ? Usually : OnlySides, std::rand() % 2 ? Codes : OnlyCodes);
        for (int swaps = std::rand() % 14; swaps > 0; swaps--) {   /* willekeurige toetsen ; dubbel mag niet */
            const int slot = std::rand() % coop::icon_rules::Count, scan = std::rand() % 5 ? 1 + std::rand() % 88 : 256 + 27 + std::rand() % 58;
            bool taken = false;
            for (const auto used : set.m_Scans)
                taken = taken || used == scan;
            if (taken || !Single(slot))
                continue;
            set.m_Icons[slot] = Icon { Frame::Key, "K" };
            set.m_Scans[slot] = static_cast<std::uint16_t>(scan);
        }
        const auto stand = static_cast<Stand>(std::rand() % 3);
        Labels labels = Everything(stand, static_cast<Tongue>(std::rand() % 3), stand == Stand::Horse && std::rand() % 2 == 0);
        labels.m_Lines = 20 + std::rand() % 17;
        Lay(plan, set, labels);
        const int why = Wrong(plan, set);
        if (why != 0 && wrong[why]++ == 0)
            std::printf("fout %d bij %d\n", why, n);
        without[Without(plan)]++;
        DrawBoard(scene, plan, set);
        full += scene.m_Full;
        most = scene.m_Count > most ? scene.m_Count : most;
    }
    std::printf("%d indelingen, fout :", all);
    for (int i = 1; i < 12; i++)
        std::printf(" %d", wrong[i]);
    std::printf(" ; tekening vol %d, meeste vormen %d ; zonder lijn (0, 1, ...) :", full, most);
    for (int i = 0; i < 12; i++)
        std::printf(" %d", without[i]);
    std::printf("\n");
}
#endif
