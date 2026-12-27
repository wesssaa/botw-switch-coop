/* Teksten van het bord en de spelleider (minigame_sign_text.hpp), en wanneer het aftellen mag (minigame_sign_rules.hpp) : zig c++ -std=c++23 -O1 tools/test_minigame_signs.cpp */
#include "../plugin/overlay/source/program/minigame_sign_rules.hpp"
#include "../plugin/overlay/source/program/minigame_sign_text.hpp"
#include "../plugin/overlay/source/program/icon_words.hpp"

#include <initializer_list>

using namespace coop::minigame_signs;
using coop::minigame_rules::Way;

static int s_Fails = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FOUT regel %d : %s\n", __LINE__, #x); s_Fails++; } } while (0)

/* Hooguit 40 tekens per regel en 3 regels per bladzijde, geen lege regel, en het past in het vak. */
static void Fits(const char* marked) {
    static char16_t out[TextBytes];
    static char text[TextBytes];
    coop::icon_words::FillPages(marked, {}, false, LineChars, PageLines, text, sizeof(text));   /* {X} : de letter van de Switch */
    int chars = 0, lines = 1, pages = 1;
    bool ok = *text != 0;
    for (const char* p = text; ; p++) {
        if (*p == '\n' || *p == '\f' || *p == 0) {
            ok &= chars > 0 && chars <= LineChars && lines <= PageLines;
            chars = 0;
            lines = *p == '\f' ? 1 : lines + 1;
            pages += *p == '\f';
            if (*p == 0)
                break;
        } else
            chars += (static_cast<unsigned char>(*p) & 0xc0) != 0x80;
    }
    const std::uint32_t n = ToGameText(text, out, TextBytes);
    ok &= n > 0 && n + 5 < static_cast<std::uint32_t>(TextBytes) && out[n] == 0 && std::strlen(text) + 1 < static_cast<std::size_t>(TextBytes);
    int breaks = 0;
    for (std::uint32_t i = 0; i + 3 < n; i++)
        breaks += out[i] == 0x0e && out[i + 1] == 0 && out[i + 2] == 4 && out[i + 3] == 0;
    ok &= breaks == pages - 1;
    if (!ok) {
        std::printf("FOUT, tekst past niet :\n%s\n", text);
        s_Fails++;
    }
}

/* Eerste moment waarop het aftellen mag, in ms na aankomst. come : dan staan ze er ; open, shut : venster ; near : hij blijft ernaast staan. */
static std::uint64_t StartsAt(std::uint64_t come, std::uint64_t open = 0, std::uint64_t shut = 0, bool near = false) {
    constexpr std::uint64_t T = 1000000;
    Chance c;
    c.Begin(T);
    for (std::uint64_t t = 0; t < 300000; t += 33)
        if (!c.Hold(T + t, t < come, t >= open && t < shut, near))
            return t;
    return ~0ull;
}

static bool About(std::uint64_t ms, std::uint64_t want) { return ms >= want && ms < want + 70; }

static void Countdown() {
    CHECK(About(StartsAt(0), ChanceMs));                       /* ze stonden er al : vijf seconden om te lezen */
    CHECK(About(StartsAt(3000), 3000 + ChanceMs));
    CHECK(About(StartsAt(16000), 16000 + ChanceMs));           /* de rit van 26-12 : nu wacht het aftellen */
    CHECK(About(StartsAt(~0ull), LateMs));                     /* ze komen nooit */
    CHECK(StartsAt(LateMs - 100) <= LateMs + ChanceMs);        /* op het nippertje */
    CHECK(About(StartsAt(0, 2000, 40000), 40000));             /* aan het lezen */
    CHECK(About(StartsAt(~0ull, 2000, 40000), 40000));
    CHECK(About(StartsAt(0, 0, 0, true), NearMs));             /* ernaast blijven staan houdt de anderen niet eeuwig op */
    for (std::uint64_t come = 0; come < 60000; come += 500)
        CHECK(StartsAt(come) >= ChanceMs && StartsAt(come) <= LateMs + ChanceMs + 70);

    /* Een nieuwe ronde begint opnieuw. */
    Chance c;
    c.Begin(1000);
    CHECK(c.Hold(1000, false, false, false) && !c.Hold(7000, false, false, false));
    c.Begin(90000);
    CHECK(c.Hold(90000, false, false, false) && c.Hold(94000, true, false, false) && !c.Hold(95000, false, false, false));
}

int main() {
    Countdown();
    CHECK(KindOf("surf2", Way::Fly) == Kind::Surf && KindOf("glide1", Way::Slide) == Kind::Glide && KindOf("zweef1", Way::Fly) == Kind::Glide);
    CHECK(KindOf("klim1", Way::Slide) == Kind::Climb && KindOf("boog1", Way::Slide) == Kind::Bow && KindOf("bow", Way::Fly) == Kind::Bow);
    CHECK(KindOf("race", Way::Climb) == Kind::Climb && KindOf("race", Way::Fly) == Kind::Glide);

    char text[TextBytes];
    for (int k = 0; k < 4; k++)
        for (int english = 0; english < 2; english++) {
            const Kind kind = static_cast<Kind>(k);
            Fits(SignText(kind, english));
            Report r;
            HostText(kind, r, false, english, text, sizeof(text));
            Fits(text);
            r.m_BestMs = 3599990;
            HostText(kind, r, false, english, text, sizeof(text));
            Fits(text);
            CHECK(std::strstr(text, "59:59.99") != nullptr);
            for (int place = 0; place <= 4; place++)
                for (int record = 0; record < 2; record++) {
                    r = { true, false, record != 0, 83450, 71230, place, 4 };
                    HostText(kind, r, true, english, text, sizeof(text));
                    Fits(text);
                    if (kind == Kind::Bow)
                        continue;
                    CHECK(std::strstr(text, "1:23.45") != nullptr && (std::strstr(text, "1:11.23") != nullptr) == (record == 0));
                }
            if (kind == Kind::Bow)
                for (int points : { 0, 1, 184 })
                    for (int place = 0; place <= 4; place++)
                        for (int record = 0; record < 2; record++) {
                            r = {};
                            r.m_Finished = true, r.m_Record = record != 0, r.m_Place = place, r.m_Players = 4, r.m_Points = points, r.m_BestPoints = 97;
                            r.m_TimeMs = 120000;
                            HostText(kind, r, true, english, text, sizeof(text));
                            Fits(text);
                            CHECK(std::strstr(text, "2:00") == nullptr && (std::strstr(text, "97") != nullptr) == (record == 0));
                            HostText(kind, r, false, english, text, sizeof(text));
                            Fits(text);
                            CHECK(std::strstr(text, "97") != nullptr);
                        }
            r = {};
            r.m_OutOfTime = true;
            HostText(kind, r, true, english, text, sizeof(text));
            Fits(text);
        }

    /* Letters buiten ASCII, en een te klein vak loopt niet over. */
    char16_t out[12];
    CHECK(ToGameText("\xc3\xa9\xe2\x80\xa6", out, 12) == 2 && out[0] == 0xe9 && out[1] == 0x2026);
    CHECK(ToGameText("0123456789\fabcdef", out, 12) <= 11);
    std::printf(s_Fails == 0 ? "bord en spelleider : goed\n" : "bord en spelleider : %d fout\n", s_Fails);
    return s_Fails != 0;
}
