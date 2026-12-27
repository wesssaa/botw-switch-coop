/* Zelfgetekende knopplaatjes (icon_draw.hpp). Alleen compileren :
   aarch64-none-elf-g++ -std=gnu++23 -Wall -Werror -fsyntax-only tools/test_icon_draw.cpp */
#include "../plugin/overlay/source/program/icon_draw.hpp"

using namespace coop::icon_draw;

/* Elke letter en elk teken : hele punten, en overal genoeg lijn om te zien maar geen dichte vlek. */
constexpr bool Lines(const char* lines, char most) {
    for (int run = 0; *lines != '\0'; lines++) {
        if (*lines != ' ' && (*lines < '0' || *lines > '8' || (run++ % 2 == 0 && *lines > most)))
            return false;
        if (*lines == ' ')
            run = 0;
    }
    return true;
}
constexpr bool AllLetters() {
    for (const char* c = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-=+,./\\;'[]`*"; *c != '\0'; c++)
        if (Letter(*c) == nullptr || !Lines(Letter(*c), '6'))
            return false;
    return Letter('a') == nullptr && Letter('@') == nullptr && Letter(' ') == nullptr;
}
static_assert(AllLetters());
constexpr const char* Symbols[] = { "@up", "@down", "@left", "@right", "@arrows", "@shift", "@caps", "@space", "@enter", "@back", "@tab", "@menu", "@view",
    "@share", "@cross", "@circle", "@square", "@tri" };
constexpr bool AllSymbols() {
    for (const char* name : Symbols)
        if (Symbol(name) == nullptr || !Lines(Symbol(name), '8') || !Drawable({ Frame::Key, {} }) == false)
            return false;
    return Symbol("@iets") == nullptr;
}
static_assert(AllSymbols());

/* Zoals in key_icons.cpp : een plaatje van 48 bij 48 om (24, 24), straal 21. */
struct Picture {
    std::uint8_t m_Points[48][48] = {};
    bool m_Full = false;

    constexpr explicit Picture(const Icon& icon) {
        IconScene scene;
        DrawIcon(scene, icon, 24.0f, 24.0f, 21.0f);
        m_Full = scene.m_Full;
        for (int y = 0; y < 48; y++)
            IconRow(scene, y, 48, m_Points[y]);
    }
    /* x, y : 1 is de straal */
    constexpr int At(float x, float y) const { return m_Points[static_cast<int>(24.0f + 21.0f * y)][static_cast<int>(24.0f + 21.0f * x)]; }
    /* hoeveel van het middelste vierkant (half zo breed als de knop) donker is, in procenten */
    constexpr int Dark() const {
        int dark = 0;
        for (int y = 8; y < 40; y++)
            for (int x = 8; x < 40; x++)
                dark += 255 - m_Points[y][x];
        return dark * 100 / (255 * 32 * 32);
    }
};
constexpr Icon A { Frame::Round, "A" }, B { Frame::Round, "B" }, E { Frame::Key, "E" }, Ctrl { Frame::Key, "CTRL" }, Space { Frame::Key, "@space" };
/* Genoeg lijn om te zien, maar niet te dik. Zo gemeten zijn de letters van het spel zelf : A 17.8, B 20.9, X 16.7, Y 13.2 procent. De
   vorige van ons waren A 26, B 37, X 27, Y 20 : te dik, zei de gebruiker (27-12-2026). */
constexpr bool Thin(const Icon& icon, int least, int most) {
    const Picture picture(icon);
    return !picture.m_Full && picture.Dark() >= least && picture.Dark() <= most;
}
static_assert(Thin(A, 15, 20) && Thin(B, 19, 25) && Thin({ Frame::Round, "X" }, 14, 19) && Thin({ Frame::Round, "Y" }, 11, 16) && Thin(E, 15, 22));
static_assert(Thin(Ctrl, 14, 25) && Thin(Space, 6, 16) && Thin({ Frame::Key, "@shift" }, 14, 25) && Thin({ Frame::Round, "@cross" }, 14, 25)
    && Thin({ Frame::Key, "WWWWW" }, 15, 30));
/* Rand : wit binnen de knop, niets erbuiten ; een toets heeft hoeken, een ronde knop niet. */
constexpr Picture PictureA(A), PictureE(E);
static_assert(PictureA.At(0.0f, -0.9f) == 255 && PictureA.At(0.8f, 0.8f) == 0 && PictureE.At(0.9f, 0.85f) == 255 && PictureE.At(0.0f, 1.1f) == 0);
/* De tekst blijft binnen de knop, ook de langste. */
constexpr bool Fits(const Icon& icon, float room) {
    bool inside = true;
    ForText(icon.m_Text, room, 1.0f, [&](float ax, float ay, float bx, float by, float pen) {
        inside = inside && Max(Abs(ax), Abs(bx)) + pen <= room + 0.01f && Max(Abs(ay), Abs(by)) + pen <= 0.7f;
    });
    return inside;
}
static_assert(Fits(Ctrl, 0.86f) && Fits({ Frame::Key, "WWWWW" }, 0.86f) && Fits({ Frame::Shoulder, "LB" }, 0.82f) && Fits(A, 0.7f));
/* Muis : de linkerknop links gevuld, de rechter rechts. */
constexpr Icon Left { Frame::Mouse, "@ml" }, Right { Frame::Mouse, "@mr" };
constexpr Picture PictureL(Left), PictureR(Right);
static_assert(PictureL.At(-0.35f, -0.45f) == 255 && PictureL.At(0.35f, -0.45f) == 0 && PictureR.At(0.35f, -0.45f) == 255 && PictureR.At(-0.35f, -0.45f) == 0);
static_assert(PictureL.At(0.0f, 0.4f) == 0 && PictureL.At(0.9f, 0.9f) == 0);
static_assert(Drawable(A) && Drawable(Ctrl) && Drawable(Left) && !Drawable({}) && !Drawable({ Frame::Key, "" }) && !Drawable({ Frame::Key, "abc" })
    && !Drawable({ Frame::Key, "ABCDEF" }) && !Drawable({ Frame::Key, "@iets" }) && !Drawable({ Frame::Mouse, "A" }));

/* Een rij van een vorm vult hetzelfde als punt voor punt meten : alle soorten lijnen en hoeken, met een grove meting ernaast. */
constexpr bool SameAsSlow() {
    SceneOf<8> s;
    s.Line(5.3f, 4.1f, 24.7f, 27.9f, 2.2f, 255);
    s.Line(28.0f, 3.0f, 26.0f, 28.5f, 1.4f, 255);
    s.Line(3.0f, 29.0f, 12.0f, 28.0f, 1.0f, 255);
    s.Box(9.0f, 22.0f, 6.0f, 4.0f, 3.0f, 255);
    s.Disc(22.0f, 8.0f, 4.5f, 255);
    for (int y = 0; y < 32; y++) {
        std::uint8_t row[32] = {};
        IconRow(s, y, 32, row);
        for (int x = 0; x < 32; x++) {
            const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
            float best = 100.0f;
            for (int n = 0; n < s.m_Count; n++) {
                const Shape& a = s.m_Shapes[n];
                float away = 0.0f;
                if (a.m_Box) {
                    const float ox = Max(Abs(px - a.m_Ax) - a.m_Bx + a.m_Round, 0.0f), oy = Max(Abs(py - a.m_Ay) - a.m_By + a.m_Round, 0.0f);
                    away = Root(ox * ox + oy * oy) - a.m_Round;
                    if (ox == 0.0f || oy == 0.0f)
                        away = Max(Abs(px - a.m_Ax) - a.m_Bx, Abs(py - a.m_Ay) - a.m_By);
                } else {
                    const float dx = a.m_Bx - a.m_Ax, dy = a.m_By - a.m_Ay, t = Clamp01(((px - a.m_Ax) * dx + (py - a.m_Ay) * dy) / (dx * dx + dy * dy));
                    const float ex = px - a.m_Ax - t * dx, ey = py - a.m_Ay - t * dy;
                    away = Root(ex * ex + ey * ey) - a.m_Round;
                }
                best = Min(best, away);
            }
            if (const float off = Clamp01(0.5f - best) * 255.0f - static_cast<float>(row[x]); off > 2.0f || off < -2.0f)
                return false;
        }
    }
    return true;
}
static_assert(SameAsSlow());
