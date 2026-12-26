// Regels voor palen langs de baan en de regel bovenin (minigame_track_rules.hpp). Bouwen : zie de andere test_minigame_*.cpp.
#include "../plugin/overlay/source/program/minigame_courses.hpp"
#include "../plugin/overlay/source/program/minigame_track_rules.hpp"

#include <cstdio>
#include <cstring>

using namespace coop::minigame_track_rules;

static int s_Bad = 0;
static void Eis(bool ok, const char* what) {
    if (!ok)
        s_Bad++, std::printf("FOUT %s\n", what);
}

int main() {
    constexpr int Slots = 12;
    for (const Course& c : coop::minigame_courses::All) {
        const int n = Posts(c);
        if (c.m_Edge.m_Half <= 0.0f) {
            Eis(n == 0, "geen afzetting, geen palen");
            continue;
        }
        const int full = 2 * static_cast<int>(Length(c) / c.m_Edge.m_Step + 0.5f);
        Eis(c.m_Own == nullptr ? n == full : n <= full && n >= full - 4, "tabel past bij de lengte van de baan");
        /* Onze eigen banen buigen tussen de poorten door (tot 8 m naast de rechte lijn) en de vlaggen buigen mee. */
        const float bend = c.m_Own != nullptr ? 8.0f : 0.0f;
        int stand = 0;
        for (int i = 0; i < n; i++) {
            float p[3], yaw = 0.0f, best = 1.0e6f;
            if (!PostAt(c, i, p, yaw))
                continue;
            stand++;
            for (float at = 0.0f; at < Length(c); at += 1.0f) {
                float q[3];
                OnLine(c, at, q);
                const float d = Flat(p, q);
                best = d < best ? d : best;
            }
            Eis(best > 11.0f - bend && best < 18.0f + bend, "paal staat naast de baan, niet erin");
            /* Aan de goede kant : even links, oneven rechts. */
            float q[3];
            OnLine(c, (static_cast<float>(i / 2) + 0.5f) * c.m_Edge.m_Step, q);
            const Side s = SideOf(std::sin(yaw), std::cos(yaw), p[0] - q[0], p[2] - q[2]);
            Eis(s == (i % 2 == 0 ? Side::Left : Side::Right), "even links, oneven rechts");
        }
        Eis(stand > n * 3 / 4, "bijna overal staat een paal");
        /* Zonder tabel komen ze op ongeveer dezelfde plek uit. */
        Course bare = c;
        bare.m_Edge.m_Posts = nullptr;
        Eis(Posts(bare) == full, "zonder tabel evenveel");
        for (int i = 0; i < n; i++) {
            float a[3], b[3], yaw;
            if (PostAt(c, i, a, yaw) && PostAt(bare, i, b, yaw))
                Eis(Flat(a, b) < 3.0f + bend, "tabel en berekening gelijk");
        }
        /* Langs de hele baan : nooit meer dan de vakken, elk vak hoogstens een paal, en altijd zicht vooruit. */
        for (int gate = 0; gate < c.m_Count; gate++) {
            const float* g = c.m_Gates[gate].m_Pos;
            int first = 0, end = 0;
            Window(c, Along(c, gate, g), Slots, first, end);
            Eis(first >= 0 && end <= n && end - first <= Slots, "binnen de vakken");
            Eis(end == n || end - first == Slots, "vol zolang er nog palen komen");
        }
        Eis(std::fabs(Along(c, 0, c.m_Start)) < 0.01f, "start is nul");
        Eis(std::fabs(Along(c, c.m_Count, c.m_Start) - Length(c)) < 0.01f, "na de finish de hele lengte");
    }

    Eis(SideOf(0, 1, 0, 50) == Side::Ahead && SideOf(0, 1, 50, 0) == Side::Left && SideOf(0, 1, -50, 0) == Side::Right && SideOf(0, 1, 0, -50) == Side::Behind,
        "kijkend naar het zuiden is oost links");
    const Course& surf = coop::minigame_courses::All[4];   /* surf1 */
    char t[64];
    GuideText(surf, 2, 87.4f, Side::Left, false, t, sizeof(t));
    Eis(std::strcmp(t, "<<  Poort 3 van 9   85 m") == 0, t);
    GuideText(surf, 2, 12.4f, Side::Right, true, t, sizeof(t));
    Eis(std::strcmp(t, "Gate 3 of 9   12 m  >>") == 0, t);
    GuideText(surf, 8, 40.0f, Side::Behind, false, t, sizeof(t));
    Eis(std::strcmp(t, "Finish   40 m  (achter je)") == 0, t);
    GuideText(surf, 8, 40.0f, Side::Behind, true, t, sizeof(t));
    Eis(std::strlen(t) <= 40, "past op de regel");
    GuideText(surf, 9, 40.0f, Side::Ahead, true, t, sizeof(t));
    Eis(t[0] == '\0', "na de finish niets");

    std::printf(s_Bad == 0 ? "alles goed\n" : "%d fout\n", s_Bad);
    return s_Bad != 0;
}
