/* Uitleg met een plaatje : de goede knop of toets, en de cirkel er precies omheen (tip_rules.hpp, tip_draw.hpp, tip_panes.hpp). Alleen
   compileren : aarch64-none-elf-g++ -std=gnu++23 -Wall -Werror -fsyntax-only tools/test_tip_rules.cpp */
#include "../plugin/overlay/source/program/tip_rules.hpp"

using namespace coop::tip_rules;
using coop::icon_draw::Abs;
using coop::icon_rules::State;
using coop::tip_draw::Spot;
using coop::tip_panes::Part;

constexpr Set Read(const char* line) {
    State s;
    coop::icon_rules::ParseLine(line, line + coop::icon_draw::Length(line), s);
    return s.m_Pad.m_Known ? s.m_Pad : s.m_Keys;
}
constexpr Set Keys = Read("I kb A=k-E B=k-@space X=k-F Y=m-@ml L=k-Q R=k-R ZL=k-@shift ZR=m-@mr P=k-ESC M=k-M LSu=k-W LSd=k-S LSl=k-A LSr=k-D LSp=k-C RSu=m-@mouse RSd=m-@mouse "
    "RSl=m-@mouse RSr=m-@mouse RSp=m-@mm Du=k-2 Dd=k-3 Dl=k-1 Dr=k-4");
constexpr Set Xbox = Read("I pad A=rrB B=rdA X=ruY Y=rlX L=s-LB R=s-RB ZL=s-LT ZR=s-RT P=r-@menu M=r-@view");
constexpr Set Swapped = Read("I pad A=rdA B=rrB X=rlX Y=ruY L=s-RT R=s-LB ZL=s-LT ZR=s-RB P=r-@menu M=r-@view");
constexpr Set Sony = Read("I pad A=rr@circle B=rd@cross X=ru@tri Y=rl@square L=s-L1 R=s-R1 ZL=s-L2 ZR=s-R2 P=r-@menu M=r-@share");
constexpr Set Moved = Read("I pad A=rdB B=rrA");
constexpr Set Same8 = Read("I pad");

static_assert(DeviceOf(Set {}, false) == Device::Game && DeviceOf(Set {}, true) == Device::Game && DeviceOf(Same8, false) == Device::Game);
static_assert(DeviceOf(Keys, true) == Device::Keys && DeviceOf(Xbox, false) == Device::Xbox && DeviceOf(Sony, false) == Device::PlayStation
    && DeviceOf(Moved, false) == Device::Moved);

/* Frames : 0 ZL, 1 L, 2 ZR, 3 R, 4 A, 5 B, 6 X, 7 Y. Het spel bedoelt de knop ; op de controller zit hij misschien ergens anders. */
constexpr int At(Device device, const Set& set, int frame) { return LookOf(device, set, frame).m_Light ? LookOf(device, set, frame).m_Frame : -1; }
static_assert(At(Device::Xbox, Xbox, 4) == 4 && At(Device::Xbox, Xbox, 6) == 6 && At(Device::Xbox, Xbox, 0) == 0 && At(Device::Xbox, Xbox, 3) == 3);
static_assert(At(Device::Xbox, Swapped, 4) == 5 && At(Device::Xbox, Swapped, 5) == 4 && At(Device::Xbox, Swapped, 6) == 7 && At(Device::Xbox, Swapped, 7) == 6
    && At(Device::Xbox, Swapped, 1) == 2 && At(Device::Xbox, Swapped, 2) == 3 && At(Device::Xbox, Swapped, 3) == 1);
static_assert(At(Device::Moved, Moved, 4) == 5 && At(Device::Moved, Moved, 5) == 4 && At(Device::Moved, Moved, 6) == 6 && At(Device::Moved, Moved, 22) == 22);
static_assert(At(Device::Xbox, Read("I pad A=s-P1 L=s-LB"), 4) == -1);   /* een knop achterop staat niet in de tekening : niets laten oplichten */
/* Niets weten, of een toetsenbord : het frame van het spel blijft. */
constexpr bool Unmoved() {
    for (int f = 0; f < Frames; f++)
        if (LookOf(Device::Game, Set {}, f) != Look { f } || LookOf(Device::Keys, Keys, f) != Look { f })
            return false;
    return true;
}
static_assert(Unmoved());

/* Elk vlak staat er een keer in, elk frame heeft er minstens een, en zonder herkend apparaat staat alles waar het spel het neerzet. */
constexpr bool Complete() {
    int have[Frames] = {};
    for (const auto& pane : coop::tip_panes::Panes) {
        if (pane.m_Frame < 0 || pane.m_Frame >= Frames || PaneAt(pane, Device::Game, Set {}) != pane.m_At || PaneAt(pane, Device::Moved, Moved) != pane.m_At)
            return false;
        have[pane.m_Frame]++;
        int same = 0;
        for (const auto& other : coop::tip_panes::Panes)
            same += Same(other.m_Name, pane.m_Name);
        if (same != 1)
            return false;
    }
    for (int n : have)
        if (n == 0)
            return false;
    return true;
}
static_assert(Complete());

/* Toetsenbord : de cirkel valt om precies de toets van dat frame, blijft in het plaatje, en komt niet op het midden van een andere toets. */
struct Circle {
    float m_X = 0.0f, m_Y = 0.0f, m_Radius = 0.0f;
};
constexpr Circle RingOf(int frame, const Set& set, Device device = Device::Keys) {
    for (const auto& pane : coop::tip_panes::Panes)
        if (pane.m_Frame == frame && pane.m_Part == Part::Ring) {
            const auto at = PaneAt(pane, device, set);
            return { 114.0f + 1.5f * at.m_X, 114.0f - 1.5f * at.m_Y, at.m_ScaleX / 0.8f * (frame < 4 ? 55.0f : frame >= 17 ? 43.0f : 32.0f) };
        }
    return {};
}
constexpr bool Around() {
    for (int f = 0; f < Frames; f++) {
        if (Buttons[f] == nullptr || f == 23 || f == 30)
            continue;
        const Circle ring = RingOf(f, Keys);
        const Spot key = coop::tip_draw::Spots[f];
        if (Abs(ring.m_X - key.m_X) > 0.1f || Abs(ring.m_Y - key.m_Y) > 0.1f || ring.m_Radius < 1.4f * key.m_Half)
            return false;
        if (ring.m_X - ring.m_Radius < -8.0f || ring.m_X + ring.m_Radius > 236.0f || ring.m_Y - ring.m_Radius < -8.0f || ring.m_Y + ring.m_Radius > 236.0f)
            return false;
        for (int g = 0; g < Frames; g++)
            if (const Spot other = coop::tip_draw::Spots[g]; g != f && Buttons[g] != nullptr && ViewOf(g) == ViewOf(f)) {
                const float dx = other.m_X - ring.m_X, dy = other.m_Y - ring.m_Y;
                if (dx * dx + dy * dy < ring.m_Radius * ring.m_Radius)
                    return false;
            }
    }
    /* omhoog : W ; omlaag : S */
    const Circle up = RingOf(17, Keys), down = RingOf(18, Keys);
    const Spot w = coop::tip_draw::SideSpot(true, 0), s = coop::tip_draw::SideSpot(true, 1);
    return up.m_X == w.m_X && Abs(up.m_Y - w.m_Y) < 0.1f && Abs(down.m_Y - s.m_Y) < 0.1f && RingOf(22, Keys).m_Radius == 0.0f && RingOf(29, Keys).m_Radius == 43.0f;
}
static_assert(Around());
/* Controllers : de cirkel staat precies om de knop van onze tekening, blijft in het plaatje, en alleen het hele kruis heeft er vier. */
constexpr bool AroundPad(Style style, Device device) {
    for (int f = 4; f < Frames; f++) {
        const Circle ring = RingOf(f, Xbox, device);
        const auto spot = coop::tip_draw::PadSpotOf(style, f);
        if (spot.m_X - spot.m_Half < 0.0f || spot.m_X + spot.m_Half > 228.0f || spot.m_Y - spot.m_Half < 0.0f || spot.m_Y + spot.m_Half > 228.0f)
            return false;
        if (ring.m_Radius == 0.0f || f == 10 || f == 15 || f == 16)
            continue;
        if (Abs(ring.m_X - spot.m_X) > 0.1f || Abs(ring.m_Y - spot.m_Y) > 0.1f || ring.m_Radius <= spot.m_Half)
            return false;
        /* niet over het midden van een andere knop */
        for (int g = 4; g < 8; g++) {
            const auto other = coop::tip_draw::PadSpotOf(style, g);
            const float dx = other.m_X - ring.m_X, dy = other.m_Y - ring.m_Y;
            if (f < 8 && g != f && dx * dx + dy * dy < ring.m_Radius * ring.m_Radius)
                return false;
        }
    }
    return true;
}
static_assert(AroundPad(Style::PlayStation, Device::PlayStation) && AroundPad(Style::Xbox, Device::Xbox));
/* A rechts, B onder, X boven, Y links. */
constexpr bool Faces(Style style) {
    const auto a = coop::tip_draw::PadSpotOf(style, 4), b = coop::tip_draw::PadSpotOf(style, 5), x = coop::tip_draw::PadSpotOf(style, 6), y = coop::tip_draw::PadSpotOf(style, 7);
    return a.m_X > b.m_X && b.m_Y > a.m_Y && x.m_Y < a.m_Y && y.m_X < b.m_X && a.m_Y == y.m_Y && b.m_X == x.m_X;
}
static_assert(Faces(Style::PlayStation) && Faces(Style::Xbox));

/* Alles past in een tekening, ook met lange namen, en de toets staat echt op zijn plek. */
constexpr bool Drawn(const Set& set, Device device) {
    coop::tip_draw::Scene scene;
    for (int sheet = 0; sheet < coop::tip_draw::Sheets; sheet++) {
        if (device == Device::Keys && sheet >= coop::tip_draw::Views)
            continue;   /* het overzicht : test_key_board.cpp */
        if (device == Device::Keys)
            DrawKeys(scene, set, sheet);
        else
            coop::tip_draw::DrawPad(scene, device == Device::Xbox ? Style::Xbox : Style::PlayStation, sheet);
        if (scene.m_Full || (scene.m_Count == 0) != (sheet == coop::tip_draw::Sheets - 1))   /* het tweede plaatje van het overzicht is leeg */
            return false;
    }
    return true;
}
static_assert(Drawn(Keys, Device::Keys) && Drawn(Xbox, Device::Xbox) && Drawn(Sony, Device::PlayStation) && Drawn(Read("I kb"), Device::Keys));
static_assert(Drawn(Read("I kb A=k-SCRL B=k-PAUSE X=k-NUM5 Y=k-CTRL L=k-HOME R=k-PGUP ZL=k-@enter ZR=k-@back P=k-NUM+ M=k-NUM- LSu=k-NUM8 LSd=k-NUM2 LSl=k-NUM4 LSr=k-NUM6 "
    "LSp=k-CTRL RSu=k-I RSd=k-K RSl=k-J RSr=k-L RSp=k-PGDN Du=k-F10 Dd=k-F11 Dl=k-F12 Dr=k-F9"), Device::Keys));
constexpr bool White(int sheet, Spot at) {
    coop::tip_draw::Scene scene;
    DrawKeys(scene, Keys, sheet);
    std::uint8_t row[2 * 228] = {};
    coop::icon_draw::Row(scene, static_cast<int>(at.m_Y), 228, row);
    const int x = static_cast<int>(at.m_X - at.m_Half * 0.8f);
    return row[2 * x] == coop::tip_draw::Cap && row[2 * x + 1] == 255;
}
static_assert(White(0, coop::tip_draw::Spots[1]) && White(1, coop::tip_draw::Spots[3]) && White(2, coop::tip_draw::Spots[4]) && White(3, coop::tip_draw::Spots[14]));

/* Klein bewaren en weer terug. */
constexpr bool Packed() {
    std::uint8_t rows[3][2 * 300] = {}, data[900] = {}, back[2 * 300] = {};
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 300; x++) {
            rows[y][2 * x] = static_cast<std::uint8_t>(y == 2 ? 0 : x < 290 ? 7 : x);
            rows[y][2 * x + 1] = static_cast<std::uint8_t>(y == 2 ? 0 : 255);
        }
    int used = 0;
    for (int y = 0; y < 3; y++) {
        const int n = PackRow(rows[y], y > 0 ? rows[y - 1] : nullptr, 300, data + used, 900 - used);
        if (n < 0 || (y == 1 && n != 1))
            return false;
        used += n;
    }
    const std::uint8_t* in = data;
    for (int y = 0; y < 3; y++) {
        in = UnpackRow(in, 300, back);
        for (int i = 0; i < 600; i++)
            if (back[i] != rows[y][i])
                return false;
    }
    return in == data + used && PackRow(rows[0], nullptr, 300, data, 5) == -1;
}
static_assert(Packed());
static_assert(Bytes({ 228, 228 }) == 0x20000 && Bytes({ 576, 288 }) == 0x6c000 && Bytes({ 576, 100 }) == 0x24000);
static_assert(ImagesOf(0) == 1 && ImagesOf(2) == 3 && ImagesOf(3) == 4 && ImagesOf(4) == 3 && ImagesOf(6) == 0);
