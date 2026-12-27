#pragma once

/*
 * Het overzicht van de knoppen (Systeem) met een controller van Xbox of PlayStation : de teksten van het spel blijven links en rechts staan,
 * op de volgorde van onze tekening, en de lijnen gaan naar de plek waar tip_draw.hpp de knop tekent. Welke teksten er zijn leest key_tips.cpp in
 * het spel. Zelfde maten als key_board.hpp (midden 0, y naar beneden). Alleen rekenen : tools/test_pad_sheet.cpp.
 */
#include "key_board.hpp"

namespace coop::pad_sheet {

    using key_board::Line;
    using key_board::Point;
    using tip_draw::Style;

    enum class Part : std::uint8_t { Share, Menu, Trigger, Bumper, Cross, Stick, Faces, Look, None };

    /* Bij welk deel hoort dit vak ? Het kruis en plus en min vult het spel op volgorde ; minus : er staat een min bij. */
    constexpr Part PartOf(const key_board::Item& item, bool minus) {
        const char* pane = item.m_Pane;
        const auto starts = [pane](const char* with) {
            for (int i = 0; with[i] != '\0'; i++)
                if (pane[i] != with[i])
                    return false;
            return true;
        };
        return starts("T_PlusMinus") ? minus ? Part::Share : Part::Menu : starts("T_CrossKey") ? Part::Cross : starts("T_Lstick") ? Part::Stick : starts("T_Rstick") ? Part::Look
            : starts("T_Z") ? Part::Trigger : starts("T_R_") ? Part::Bumper : Part::Faces;
    }

    struct Entry {
        Part m_Part = Part::None;
        bool m_Right = false;     /* aan welke kant de tekst staat */
        bool m_Small = false;     /* "[Indrukken] ..." : dicht onder de vorige */
        float m_Y = 0.0f;         /* waar het spel hem zette, voor de volgorde */

        constexpr bool operator==(const Entry&) const = default;
    };
    struct Entries {
        static constexpr int Room = 24;
        Entry m_All[Room];
        int m_Count = 0;

        constexpr void Add(const Entry& entry) {
            if (m_Count < Room)
                m_All[m_Count++] = entry;
        }
        constexpr bool operator==(const Entries&) const = default;
    };
    struct Page {
        float m_Y[Entries::Room] = {};   /* nieuwe hoogte van elke tekst */
        Line m_Lines[40];
        int m_Count = 0;

        constexpr void Add(Point a, Point b) {
            if (m_Count < 40 && (a.m_X != b.m_X || a.m_Y != b.m_Y))
                m_Lines[m_Count++] = { a, b };
        }
    };

    inline constexpr float Scale = 0.8f, Top = -70.0f;   /* de tekening is groter dan die van het spel ; bovenkant van het lijf */
    inline constexpr float PictureY = Top + (144.0f - tip_draw::WholeAt.m_Y) * Scale;
    inline constexpr float Bar = 196.0f, FirstY = -118.0f, Step = 28.0f, SmallStep = 23.0f, HalfRow = 12.0f, Below = 150.0f;

    /* Een punt van de controller op het scherm. */
    constexpr Point On(Style style, float x, float y) { return { x * tip_draw::WholeWide(style) * Scale, Top + y * tip_draw::WholeWide(style) * Scale }; }

    constexpr Page Lay(const Entries& entries, Style style) {
        const bool ps = style == Style::PlayStation;
        const auto& parts = ps ? tip_draw::play::Parts : tip_draw::xbox::Parts;
        Page page;
        for (const bool right : { false, true }) {
            const float side = right ? 1.0f : -1.0f;
            float free = -1000.0f;   /* hoger mag de volgende niet */
            const auto group = [&](Part part, float wish, auto&& wire) {
                int all[Entries::Room] = {}, count = 0;
                for (int i = 0; i < entries.m_Count; i++)
                    if (entries.m_All[i].m_Part == part && entries.m_All[i].m_Right == right) {
                        int at = count++;
                        for (; at > 0 && entries.m_All[all[at - 1]].m_Y > entries.m_All[i].m_Y; at--)
                            all[at] = all[at - 1];
                        all[at] = i;
                    }
                if (count == 0)
                    return;
                float high = 0.0f;
                for (int i = 1; i < count; i++)
                    high += entries.m_All[all[i]].m_Small ? SmallStep : Step;
                float y = icon_draw::Max(wish - high / 2.0f, free);
                const float first = y;
                for (int i = 0; i < count; i++) {
                    y += i == 0 ? 0.0f : entries.m_All[all[i]].m_Small ? SmallStep : Step;
                    page.m_Y[all[i]] = y;
                }
                free = y + Step;
                page.Add({ side * Bar, first - HalfRow }, { side * Bar, y + HalfRow });
                wire(icon_draw::Min(icon_draw::Max(wish, first - HalfRow + 2.0f), y + HalfRow - 2.0f));
            };
            /* Boven langs, en dan omlaag. */
            const auto over = [&](tip_draw::At to, float half) {
                return [&page, side, to, half, style](float y) {
                    const Point end = On(style, to.m_X, to.m_Y - half);
                    page.Add({ side * Bar, y }, { end.m_X, y });
                    page.Add({ end.m_X, y }, { end.m_X, end.m_Y + 3.0f });
                };
            };
            /* Recht opzij. */
            const auto beside = [&](float x) {
                return [&page, side, x, style](float y) { page.Add({ side * Bar, y }, { side * (On(style, x, 0.0f).m_X - 3.0f), y }); };
            };
            /* Onder langs, en dan omhoog. */
            const auto under = [&](tip_draw::At to, float half) {
                return [&page, side, to, half, style](float y) {
                    const Point end = On(style, to.m_X, to.m_Y + half);
                    page.Add({ side * Bar, y }, { end.m_X, y });
                    page.Add({ end.m_X, y }, { end.m_X, end.m_Y - 3.0f });
                };
            };
            group(Part::Share, FirstY, over(parts.m_Share, ps ? 0.0255f : 0.0235f));
            group(Part::Menu, FirstY, over(parts.m_Menu, ps ? 0.0255f : 0.0235f));
            group(Part::Trigger, On(style, 0.0f, ps ? -0.040f : -0.030f).m_Y, beside(ps ? 0.350f : 0.319f));
            group(Part::Bumper, On(style, 0.0f, ps ? 0.012f : 0.045f).m_Y, beside(ps ? 0.362f : 0.358f));
            const auto cross = [&] { ps ? group(Part::Cross, On(style, 0.0f, parts.m_Cross.m_Y).m_Y, beside(-parts.m_Cross.m_X + 0.081f)) : group(Part::Cross, Below, under(parts.m_Cross, 0.0715f)); };
            const auto stick = [&] { ps ? group(Part::Stick, Below, under(parts.m_Stick, 0.066f)) : group(Part::Stick, On(style, 0.0f, parts.m_Stick.m_Y).m_Y, beside(-parts.m_Stick.m_X + 0.0645f)); };
            if (ps)
                cross(), stick();
            else
                stick(), cross();
            group(Part::Faces, On(style, 0.0f, parts.m_Faces.m_Y).m_Y, beside(parts.m_Faces.m_X + (ps ? 0.1165f : 0.1045f)));
            group(Part::Look, Below, under(parts.m_Look, ps ? 0.066f : 0.0645f));
        }
        return page;
    }

}
