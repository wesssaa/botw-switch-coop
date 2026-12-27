/* Het overzicht van de knoppen met een controller van Xbox of PlayStation (pad_sheet.hpp) : geen kruisingen, elke lijn eindigt bij zijn knop, geen teksten
   over elkaar en alles op de bladzijde. Ook als het spel nog niet elke tekst laat zien. Alleen compileren :
   aarch64-none-elf-g++ -std=gnu++23 -Wall -Werror -fsyntax-only -fconstexpr-ops-limit=4000000000 tools/test_pad_sheet.cpp */
#include "../plugin/overlay/source/program/pad_sheet.hpp"

using namespace coop::pad_sheet;
using coop::icon_draw::Abs;
using coop::icon_draw::Max;
using coop::icon_draw::Min;
using coop::key_board::ItemsOf;
using coop::key_board::Stand;

struct Text {
    const char* m_Pane;
    float m_X, m_Y;   /* plek in het spel, y naar beneden */
};
/* Vakken zoals het spel ze heeft. */
constexpr Text Foot[] = { { "T_X_00", 228, -27 }, { "T_A_00", 228, 1 }, { "T_B_00", 228, 29 }, { "T_Y_00", 228, -13 }, { "T_Rstick_00", 228, 96 }, { "T_Rstick_01", 204, 110 },
    { "T_CrossKey_00", -232, 15 }, { "T_CrossKey_01", -232, 43 }, { "T_CrossKey_02", -232, 71 }, { "T_PlusMinus_00", 228, -80 }, { "T_PlusMinus_01", -232, -100 },
    { "T_ZR_00", 228, 158 }, { "T_R_00", 228, 192 }, { "T_R_02", -232, 192 }, { "T_Lstick_00", -232, -61 }, { "T_Lstick_01", -204, -38 }, { "T_ZL_00", -232, 158 } };
constexpr Text Horse[] = { { "T_X_01", 228, -27 }, { "T_A_01", 228, 1 }, { "T_B_01", 228, 29 }, { "T_Y_01", 228, -13 }, { "T_Rstick_02", 228, 96 }, { "T_Rstick_03", 204, 110 },
    { "T_CrossKey_03", -232, 54 }, { "T_CrossKey_04", -232, 82 }, { "T_PlusMinus_02", 228, -80 }, { "T_PlusMinus_03", -232, -94 }, { "T_ZR_01", 228, 158 }, { "T_R_03", 228, 192 },
    { "T_R_01", -232, 192 }, { "T_Lstick_02", -232, -55 }, { "T_Lstick_03", -232, -27 }, { "T_Lstick_06", -232, 1 }, { "T_ZL_01", -230, 158 } };
constexpr Text Seal[] = { { "T_A_02", 228, -41 }, { "T_B_02", 228, -13 }, { "T_Lstick_04", -232, -42 }, { "T_Lstick_05", -232, -12 }, { "T_ZL_02", -230, 158 },
    { "T_CrossKey_06", -232, 59 }, { "T_CrossKey_07", -232, 87 }, { "T_ZR_02", 228, 158 }, { "T_PlusMinus_04", 228, -76 }, { "T_PlusMinus_05", -232, -76 }, { "T_Rstick_04", 228, 96 },
    { "T_Rstick_05", 204, 110 } };

constexpr bool Known(const Text& text, Stand stand) {
    const auto items = ItemsOf(stand);
    for (int i = 0; i < items.m_Count; i++)
        if (coop::icon_draw::Same(items.m_All[i].m_Pane, text.m_Pane))
            return true;
    return false;
}
constexpr bool Hits(const Line& a, const Line& b) {
    const auto low = [](float p, float q) { return Min(p, q) - 2.0f; };
    const auto high = [](float p, float q) { return Max(p, q) + 2.0f; };
    return low(a.m_From.m_X, a.m_To.m_X) < high(b.m_From.m_X, b.m_To.m_X) && low(b.m_From.m_X, b.m_To.m_X) < high(a.m_From.m_X, a.m_To.m_X)
        && low(a.m_From.m_Y, a.m_To.m_Y) < high(b.m_From.m_Y, b.m_To.m_Y) && low(b.m_From.m_Y, b.m_To.m_Y) < high(a.m_From.m_Y, a.m_To.m_Y);
}
constexpr bool Joined(const Line& a, const Line& b) {   /* de volgende hoort eraan vast */
    return (a.m_To.m_X == b.m_From.m_X && a.m_To.m_Y == b.m_From.m_Y) || (a.m_From.m_X == a.m_To.m_X && a.m_From.m_X == b.m_From.m_X && b.m_From.m_Y > a.m_From.m_Y && b.m_From.m_Y < a.m_To.m_Y);
}

/* 0 : goed. without : deze teksten laat het spel nog niet zien. */
template <int N>
constexpr int Wrong(const Text (&texts)[N], Stand stand, Style style, unsigned without) {
    Entries entries;
    for (int i = 0; i < N; i++) {
        if (!Known(texts[i], stand))
            return 1;
        if ((without >> i & 1) != 0)
            continue;
        const auto items = ItemsOf(stand);
        for (int k = 0; k < items.m_Count; k++)
            if (coop::icon_draw::Same(items.m_All[k].m_Pane, texts[i].m_Pane))
                entries.Add({ PartOf(items.m_All[k], texts[i].m_Pane[1] == '_' && texts[i].m_X < 0.0f), texts[i].m_X > 0.0f, items.m_All[k].m_Small, texts[i].m_Y });
    }
    const Page page = Lay(entries, style);
    if (page.m_Count > (stand == Stand::Seal ? 30 : 36))   /* zoveel rechte stukken heeft de bladzijde */
        return 2;
    for (int i = 0; i < entries.m_Count; i++) {
        if (page.m_Y[i] < -125.0f || page.m_Y[i] > 200.0f)
            return 3;
        for (int k = 0; k < i; k++)
            if (entries.m_All[i].m_Right == entries.m_All[k].m_Right && Abs(page.m_Y[i] - page.m_Y[k]) < SmallStep - 0.1f)
                return 4;
    }
    for (int i = 0; i < page.m_Count; i++) {
        const Line& a = page.m_Lines[i];
        if (a.m_From.m_X != a.m_To.m_X && a.m_From.m_Y != a.m_To.m_Y)
            return 5;
        for (int k = i + 1; k < page.m_Count; k++)
            if (Hits(a, page.m_Lines[k]) && !(k == i + 1 && Joined(a, page.m_Lines[k])))
                return 6;
    }
    /* Elk deel met een tekst krijgt een balk en een lijn naar zijn plek. */
    const auto& parts = style == Style::PlayStation ? coop::tip_draw::play::Parts : coop::tip_draw::xbox::Parts;
    for (const Entry& entry : entries.m_All) {
        const coop::tip_draw::At* to = entry.m_Part == Part::Share ? &parts.m_Share : entry.m_Part == Part::Menu ? &parts.m_Menu : entry.m_Part == Part::Cross ? &parts.m_Cross
            : entry.m_Part == Part::Stick ? &parts.m_Stick : entry.m_Part == Part::Faces ? &parts.m_Faces : entry.m_Part == Part::Look ? &parts.m_Look : nullptr;
        if (to == nullptr)
            continue;
        const Point at = On(style, to->m_X, to->m_Y);
        bool there = false;
        for (int i = 0; i < page.m_Count; i++)
            there |= Abs(page.m_Lines[i].m_To.m_X - at.m_X) + Abs(page.m_Lines[i].m_To.m_Y - at.m_Y) < 45.0f;
        if (!there)
            return 7;
    }
    return 0;
}
template <int N>
constexpr bool Good(const Text (&texts)[N], Stand stand) {
    for (const Style style : { Style::PlayStation, Style::Xbox }) {
        unsigned random = 7;
        for (int i = 0; i < 400; i++) {
            random = random * 1664525u + 1013904223u;
            if (Wrong(texts, stand, style, i == 0 ? 0u : i <= N ? 1u << (i - 1) : random >> 9 & random >> 3) != 0)
                return false;
        }
    }
    return true;
}
static_assert(Good(Foot, Stand::Foot));
static_assert(Good(Horse, Stand::Horse));
static_assert(Good(Seal, Stand::Seal));
