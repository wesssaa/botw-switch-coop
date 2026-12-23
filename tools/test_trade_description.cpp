#include "../plugin/overlay/source/program/clip_text.hpp"
#include "../plugin/overlay/source/program/trade_description.hpp"

#include <cassert>
#include <cstring>

/* Bij het vertalen al gecontroleerd. */
constexpr bool Clips(const char* in, int max, const char* expected, std::size_t cap = 64) {
    char text[64] = {};
    for (std::size_t i = 0; in[i] != '\0'; i++)
        text[i] = in[i];
    coop::ClipText(text, cap, text, max);   /* in dezelfde buffer, zoals FitBanner */
    std::size_t i = 0;
    while (text[i] != '\0' && text[i] == expected[i])
        i++;
    return text[i] == expected[i];
}
static_assert(Clips("11 × Fee", 8, "11 × Fee"));
static_assert(Clips("11 × Fee", 7, "11 × F…"));
static_assert(Clips("Appel en peer", 9, "Appel en…"));
static_assert(Clips("Appel en peer", 7, "Appel…"));      /* geen spatie voor "…" */
static_assert(Clips("ééééééé", 46, "éé…", 9));           /* de buffer is de grens */
static_assert(Clips("Paddenstoelenspies (bescherming)", 12, "Paddenstoel…"));
static_assert(Clips("", 5, ""));
static_assert(coop::TextLength("3 × Één") == 7);

int main() {
    char text[128];
    using coop::transfers::DescribeItem;
    const auto is = [&](const char* expected) { return std::strcmp(text, expected) == 0; };

    DescribeItem(text, sizeof(text), "Fee", 11, 0, 0, 0);
    assert(is("11 × Fee"));
    DescribeItem(text, sizeof(text), "Fee", 1, 0, 0, 0);
    assert(is("Fee"));
    DescribeItem(text, sizeof(text), "Fakkel", 1, 800, 0, 0);
    assert(is("Fakkel · Dur. 8"));
    DescribeItem(text, sizeof(text), "Roestig zwaard", 1, 2450, 0x01, 7);
    assert(is("Roestig zwaard · Aanval +7 · Dur. 25"));
    DescribeItem(text, sizeof(text), "Roestig zwaard", 1, 2500, 0x80000002, 7);
    assert(is("Roestig zwaard · Duurzaamheid +7 (goud) · Dur. 25"));
    DescribeItem(text, sizeof(text), "Boog", 1, 4000, 0x10, 5);
    assert(is("Boog · Schoten ×5 · Dur. 40"));
    DescribeItem(text, sizeof(text), "Bow", 1, 4000, 0x40, 0, true);
    assert(is("Bow · Quick shot · Dur. 40"));
    DescribeItem(text, sizeof(text), "Schild", 1, 5000, 0x100, 8);
    assert(is("Schild · Verdediging +8 · Dur. 50"));
}
