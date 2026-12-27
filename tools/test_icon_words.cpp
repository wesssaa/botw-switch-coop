/* Namen van knoppen en toetsen in onze eigen teksten (icon_words.hpp), ook op de borden van de minigames : zig c++ -std=c++23 -O1 tools/test_icon_words.cpp */
#include "../plugin/overlay/source/program/icon_words.hpp"
#include "../plugin/overlay/source/program/minigame_sign_text.hpp"

#include <cstdio>
#include <string>

using namespace coop::icon_words;
using coop::icon_rules::State;

static int s_Fails = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FOUT regel %d : %s\n", __LINE__, #x); s_Fails++; } } while (0)

static State Line(const char* pad, const char* keys = nullptr) {
    State s;
    CHECK(coop::icon_rules::ParseLine(pad, pad + std::strlen(pad), s));
    if (keys != nullptr)
        CHECK(coop::icon_rules::ParseLine(keys, keys + std::strlen(keys), s));
    return s;
}
static std::string Say(const char* text, const coop::icon_rules::Set& set, bool english = false) {
    char out[256];
    Fill(text, set, english, out, sizeof(out));
    return out;
}

int main() {
    const coop::icon_rules::Set none;
    const auto keys = Line("I kb A=k-E B=k-@shift X=k-@space Y=m-@ml ZL=k-Q ZR=m-@mr P=k-M LS=k-WASD RS=m-@mouse").m_Keys;
    const auto xbox = Line("I pad A=rrB B=rdA X=ruY Y=rlX L=s-LB ZL=s-LT ZR=s-RT P=r-@menu").m_Pad;
    CHECK(Say("Druk op {A} ({P}), stuur met {LS}", none) == "Druk op A (+), stuur met de linkerstick");
    CHECK(Say("Druk op {A} ({P}), stuur met {LS}", keys) == "Druk op E (M), stuur met WASD");
    CHECK(Say("Press {A} ({P}), aim with {RS}", xbox, true) == "Press B (Menu), aim with the right stick");
    CHECK(Say("{X} is springen. {X} dus, met {X}", keys) == "Spatie is springen. Spatie dus, met spatie");
    CHECK(Say("Naam {B} en {iets} en {", none) == "Naam B en {iets} en {" && Say("{Z}{}", keys) == "{Z}{}");
    CHECK(Say("%s \xc2\xb7 {L}+{R}+{X}", none) == "%s \xc2\xb7 L+R+X");
    char small[8];
    Fill("Druk op {X}", keys, false, small, sizeof(small));
    CHECK(std::strcmp(small, "Druk op") == 0);

    /* Elk bord met elke besturing : 40 tekens, 3 regels, geen lege regel, geen haken over, en het past. */
    const auto wide = Line("I kb A=m-@mr B=m-@ml X=m-@m4 Y=m-@m5 ZL=m-@ml ZR=m-@mr LS=k-@arrows RS=m-@mouse").m_Keys;
    using namespace coop::minigame_signs;
    for (const auto* set : { &none, &keys, &xbox, &wide })
        for (int kind = 0; kind < 4; kind++)
            for (int english = 0; english < 2; english++)
                for (int who = 0; who < 2; who++) {
                    char in[TextBytes], out[TextBytes];
                    if (who == 0)
                        std::snprintf(in, sizeof(in), "%s", SignText(static_cast<Kind>(kind), english));
                    else
                        HostText(static_cast<Kind>(kind), {}, false, english, in, sizeof(in));
                    FillPages(in, *set, english, LineChars, PageLines, out, sizeof(out));
                    int chars = 0, lines = 1;
                    bool ok = std::strlen(out) + 40 < sizeof(out) && std::strpbrk(out, "{}") == nullptr;
                    for (const char* p = out; ; p++) {
                        if (*p == '\n' || *p == '\f' || *p == 0) {
                            ok &= chars > 0 && chars <= LineChars && lines <= PageLines;
                            chars = 0;
                            lines = *p == '\f' ? 1 : lines + 1;
                            if (*p == 0)
                                break;
                        } else
                            chars += (static_cast<unsigned char>(*p) & 0xc0) != 0x80;
                    }
                    if (!ok) {
                        std::printf("FOUT, bord past niet :\n%s\n", out);
                        s_Fails++;
                    }
                    if (set == &wide && who == 0 && kind == 0 && !english)
                        for (const char* p = out; *p != 0; p++)
                            std::putchar(*p == '\f' ? '|' : *p);
                }
    std::printf("\n%s (%d fouten)\n", s_Fails == 0 ? "goed" : "FOUT", s_Fails);
    return s_Fails != 0;
}
