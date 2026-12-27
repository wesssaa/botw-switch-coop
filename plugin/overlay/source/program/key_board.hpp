#pragma once

/*
 * Het overzicht van de knoppen (Systeem, "Basisbesturing") voor wie met toetsenbord en muis speelt : een groot toetsenbord en een muis, met de
 * teksten in rijen erboven en eronder en van elke tekst een lijn naar zijn toets. Elke toets die oplicht heeft uitleg, en twee lijnen kruisen
 * elkaar nooit. Welke teksten er zijn leest key_tips.cpp in het spel ; waar een toets zit, zegt de launcher (regel P, icon_rules.hpp).
 * Alleen rekenen, geen spelcode : tools/test_key_board.cpp.
 *
 * Maten in eenheden van het vlak van het spel (720 hoog), het midden is (0, 0), y naar beneden.
 */
#include "icon_rules.hpp"
#include "tip_draw.hpp"

#include <cstdint>
#include <initializer_list>

namespace coop::key_board {

    using icon_draw::Abs;
    using icon_draw::Frame;
    using icon_draw::Icon;
    using icon_draw::Max;
    using icon_draw::Min;
    using icon_draw::Same;
    using icon_rules::Set;

    struct Rect {
        float m_X = 0.0f, m_Y = 0.0f, m_W = 0.0f, m_H = 0.0f;   /* midden en halve maat */
    };
    struct Point {
        float m_X = 0.0f, m_Y = 0.0f;
    };

    /* ---- De teksten ---- */

    enum class Stand : std::uint8_t { Foot, Horse, Seal };
    inline constexpr int Stands = 3;
    inline constexpr const char* StandNames[Stands] = { "N_Kihon_00", "N_Uma_00", "N_Suna_00" };

    enum class Tongue : std::uint8_t { Dutch, English, Other };   /* taal van het spel ; Other : onze eigen woorden in het Engels */

    /* Een tekstvak van het spel dat we gebruiken, en waar het over gaat. Alleen wat te zien is telt : het spel wisselt er een paar (springen op X
       of B). Op de motor laat het de bladzijde van het paard zien, met andere teksten in dezelfde vakken. */
    struct Item {
        const char* m_Pane;
        const char* m_Names[4];        /* een van deze knoppen (icon_rules::Names) ; geen : over, met een toetsenbord nooit te zien */
        const char* m_Own[2] = {};     /* Nederlands en Engels ; leeg : de tekst die het spel er zelf in zet */
        bool m_Group = false;          /* alle knoppen in een zin, zonder lijn */
        bool m_Small = false;          /* de iets kleinere blauwe letters van het spel, voor een stick indrukken */
    };
    struct Switched {
        const char *m_Name, *m_Text[2];
    };
    inline constexpr const char* Switching[2] = { "Wisselen", "Change" };
    inline constexpr Switched Switches[] = { { "Dl", { "schild", "shield" } }, { "Du", { "rune", "rune" } }, { "BW", { "boog", "bow" } }, { "Dr", { "wapen", "weapon" } } };
    /* Vakken die het spel zelf op volgorde van vrijspelen vult, krijgen hun tekst altijd van ons. Rijdend kan Link niet van rune wisselen. */
    inline constexpr Item FootItems[] = {
        { "T_Lstick_00", { "LSu", "LSl", "LSd", "LSr" } }, { "T_Lstick_01", { "LSp" }, { "Bukken", "Crouch" }, false, true }, { "T_ZL_00", { "ZL" } }, { "T_R_02", { "L" } },
        { "T_CrossKey_00", { "Dl", "Du", "BW", "Dr" }, { "", "" }, true }, { "T_CrossKey_01", { "Dd" }, { "Fluiten", "Whistle" } },
        { "T_CrossKey_02", { "WR" }, { "Whistle sprinten", "Whistle Sprint" } }, { "T_PlusMinus_00", { "P" }, { "Menu, spullen", "Menu" } },
        { "T_PlusMinus_01", { "M" }, { "Kaart", "Map" } }, { "T_X_00", { "X" } }, { "T_XB_00", { "X" } }, { "T_A_00", { "A" } }, { "T_B_00", { "B" } },
        { "T_BX_00", { "B" } }, { "T_Y_00", { "Y" } }, { "T_ZR_00", { "ZR" } }, { "T_R_00", { "R" } }, { "T_Rstick_00", { "RSu", "RSl", "RSd", "RSr" } },
        { "T_Rstick_01", { "RSp" }, { "Verrekijker", "Scope" }, false, true },
    };
    inline constexpr Item HorseItems[] = {
        { "T_Lstick_02", { "LSu" } }, { "T_Lstick_03", { "LSl", "LSr" } }, { "T_Lstick_06", { "LSd" } }, { "T_ZL_01", { "ZL" } }, { "T_R_01", { "L" } },
        { "T_CrossKey_03", { "Dl", "BW", "Dr" }, { "", "" }, true }, { "T_CrossKey_04", { "Dd" }, { "Fluiten", "Whistle" } }, { "T_CrossKey_05", {} },
        { "T_PlusMinus_02", { "P" }, { "Menu, spullen", "Menu" } }, { "T_PlusMinus_03", { "M" }, { "Kaart", "Map" } }, { "T_X_01", { "X" } },
        { "T_XB_01", { "X" } }, { "T_A_01", { "A" } }, { "T_B_01", { "B" } }, { "T_BX_01", { "B" } }, { "T_Y_01", { "Y" } }, { "T_ZR_01", { "ZR" } }, { "T_R_03", { "R" } },
        { "T_Rstick_02", { "RSu", "RSl", "RSd", "RSr" } }, { "T_Rstick_03", { "RSp" }, { "Verrekijker", "Scope" }, false, true },
    };
    inline constexpr Item SealItems[] = {
        { "T_Lstick_04", { "LSl", "LSr" } }, { "T_Lstick_05", { "LSd" } }, { "T_ZL_02", { "ZL" } }, { "T_CrossKey_06", { "Dl", "BW", "Dr" }, { "", "" }, true },
        { "T_CrossKey_07", { "Dd" }, { "Fluiten", "Whistle" } }, { "T_CrossKey_08", {} }, { "T_PlusMinus_04", { "P" }, { "Menu, spullen", "Menu" } },
        { "T_PlusMinus_05", { "M" }, { "Kaart", "Map" } }, { "T_A_02", { "A" } }, { "T_AX_00", { "X" } }, { "T_B_02", { "B" } }, { "T_BX_02", { "A" } },
        { "T_ZR_02", { "ZR" } }, { "T_Rstick_04", { "RSu", "RSl", "RSd", "RSr" } }, { "T_Rstick_05", { "RSp" }, { "Verrekijker", "Scope" }, false, true },
    };
    struct Items {
        const Item* m_All;
        int m_Count;
    };
    constexpr Items ItemsOf(Stand stand) {
        return stand == Stand::Foot ? Items { FootItems, sizeof(FootItems) / sizeof(Item) }
            : stand == Stand::Horse ? Items { HorseItems, sizeof(HorseItems) / sizeof(Item) } : Items { SealItems, sizeof(SealItems) / sizeof(Item) };
    }

    /* Dezelfde woorden als op de toetsenpagina en in F7 van de launcher (GameActions), waar het spel iets anders of iets vaags zegt : te paard heet
       aansporen in het Nederlands « Af! », en op de motor springen er twee knoppen (L de motor, X Link zelf eraf). Alleen als het spel Nederlands of
       Engels is ; leeg : de tekst van het spel. */
    struct Saying {
        const char *m_Pane, *m_Text[2], *m_Bike[2];   /* m_Bike : op de motor, die dezelfde vakken gebruikt als het paard */
    };
    inline constexpr Saying Sayings[] = {
        { "T_ZL_00", { "Schild, richten", "Shield, Target" }, {} }, { "T_R_02", { "Rune gebruiken", "Use Rune" }, {} }, { "T_A_00", { "Doen, praten", "Use, Talk" }, {} },
        { "T_B_00", { "Rennen / wapen wegdoen", "Run / Put Away" }, {} }, { "T_XB_00", { "Rennen / wapen wegdoen", "Run / Put Away" }, {} }, { "T_Y_00", { "Slaan", "Attack" }, {} },
        { "T_Lstick_03", { "Sturen", "Steer" }, { "Sturen", "Steer" } }, { "T_Lstick_06", { "Inhouden", "Slow Down" }, { "Wheelie", "Wheelie" } },
        { "T_ZL_01", { "Camera achter je", "Reset Camera" }, { "Camera achter je", "Reset Camera" } }, { "T_R_01", {}, { "Motor laten springen", "Bike Jump" } },
        { "T_CrossKey_04", {}, { "Claxon", "Horn" } }, { "T_X_01", { "Eraf springen", "Jump Off" }, { "Eraf springen", "Jump Off" } },
        { "T_BX_01", { "Eraf springen", "Jump Off" }, { "Eraf springen", "Jump Off" } }, { "T_A_01", { "Aansporen, sneller", "Spur On" }, {} },
        { "T_B_01", { "Afstappen", "Get Off" }, { "Remmen / afstappen", "Brake / Get Off" } }, { "T_XB_01", { "Afstappen", "Get Off" }, { "Remmen / afstappen", "Brake / Get Off" } },
        { "T_Y_01", { "Slaan", "Attack" }, { "Slaan", "Attack" } }, { "T_Lstick_04", { "Sturen", "Steer" }, {} }, { "T_ZL_02", { "Camera achter je", "Reset Camera" }, {} },
        { "T_A_02", { "Sneller", "Faster" }, {} }, { "T_BX_02", { "Sneller", "Faster" }, {} }, { "T_B_02", { "Afstappen", "Get Off" }, {} }, { "T_AX_00", { "Afstappen", "Get Off" }, {} },
    };
    constexpr const char* Say(const Item& item, Tongue tongue, bool bike) {
        for (const auto& to : Sayings)
            if (tongue != Tongue::Other && Same(to.m_Pane, item.m_Pane))
                if (const char* text = (bike ? to.m_Bike : to.m_Text)[tongue == Tongue::Dutch ? 0 : 1]; text != nullptr)
                    return text;
        return item.m_Own[tongue == Tongue::Dutch ? 0 : 1];
    }
    inline constexpr int OwnRoom = 40;   /* letters in een vak met een tekst van ons, met de naam van de toets ervoor */
    constexpr bool MaySay(const Item& item) {
        return Say(item, Tongue::Dutch, false) != nullptr || Say(item, Tongue::Dutch, true) != nullptr;
    }
    /* L op de motor : daaraan is te zien dat het spel die laat zien en niet het paard. */
    inline constexpr const char *BikePane = "T_R_01", *BikeText[2] = { "Springen", "Zero Jump" };

    /* Zo breed is een teken in het lettertype van deze teksten (Caption_00, 19 breed), van spatie tot en met tilde. 0 : zit er niet in. */
    inline constexpr std::uint8_t Widths[] = { 6, 7, 9, 0, 0, 0, 13, 6, 7, 7, 9, 13, 6, 8, 6, 7, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 7, 7, 13, 13, 13, 13, 0, 12, 13, 13, 14,
        12, 11, 14, 14, 5, 8, 12, 11, 16, 14, 14, 12, 14, 13, 12, 11, 14, 12, 17, 12, 11, 12, 7, 7, 7, 0, 9, 0, 11, 11, 10, 11, 11, 5, 11, 11, 4, 5, 10, 4, 15, 11, 11, 11, 11, 6, 9,
        6, 11, 9, 13, 9, 10, 10, 0, 0, 0, 0 };
    inline constexpr float LetterWide = 16.15f, SmallWide = 15.2f;

    /* Een tekst in het spel. */
    struct Words {
        static constexpr int Room = 96;
        char16_t m_Text[Room] = {};
        int m_Length = 0;

        constexpr void Add(char16_t c) {
            if (m_Length + 1 < Room)
                m_Text[m_Length++] = c;
        }
        constexpr void Add(const char* text) {
            for (; *text != '\0'; text++)
                Add(static_cast<char16_t>(static_cast<unsigned char>(*text)));
        }
        constexpr void Add(const Words& words) {
            for (int i = 0; i < words.m_Length; i++)
                Add(words.m_Text[i]);
        }
        constexpr float Wide(bool small = false) const {
            float sum = 0.0f;
            for (int i = 0; i < m_Length; i++) {
                const int at = m_Text[i] - u' ';
                sum += at < 0 ? 0.0f : at < static_cast<int>(sizeof(Widths)) ? static_cast<float>(Widths[at]) : m_Text[i] < 0x250 ? 11.0f : 19.0f;
            }
            return sum * (small ? SmallWide : LetterWide) / 19.0f + 2.0f;   /* de letters staan schuin */
        }
        /* Japans of Chinees. In een andere taal is dat een restje uit de bladzijde zelf, waar het spel nooit een vertaling in zette. */
        constexpr bool Asian() const {
            for (int i = 0; i < m_Length; i++)
                if (m_Text[i] >= 0x3040 && m_Text[i] < 0xa000)
                    return true;
            return false;
        }
        constexpr bool operator==(const Words& to) const {
            if (m_Length != to.m_Length)
                return false;
            for (int i = 0; i < m_Length; i++)
                if (m_Text[i] != to.m_Text[i])
                    return false;
            return true;
        }
    };

    /* Zo heet een toets of muisknop in een zin. */
    constexpr void AddName(Words& words, const Icon& icon, bool dutch) {
        struct Named {
            const char *m_Text, *m_Own[2];
        };
        constexpr Named named[] = { { "@space", { "spatie", "space" } }, { "@shift", { "shift", "shift" } }, { "@caps", { "caps lock", "caps lock" } }, { "@enter", { "enter", "enter" } },
            { "@back", { "backspace", "backspace" } }, { "@tab", { "tab", "tab" } }, { "@menu", { "menu", "menu" } }, { "@up", { "pijl omhoog", "arrow up" } },
            { "@down", { "pijl omlaag", "arrow down" } }, { "@left", { "pijl links", "arrow left" } }, { "@right", { "pijl rechts", "arrow right" } },
            { "@ml", { "muis links", "left click" } }, { "@mr", { "muis rechts", "right click" } }, { "@mm", { "muiswiel", "mouse wheel" } }, { "@m4", { "muis 4", "mouse 4" } },
            { "@m5", { "muis 5", "mouse 5" } }, { "@mouse", { "muis", "mouse" } }, { "\\", { "backslash", "backslash" } }, { "`", { "accent", "accent" } } };
        for (const auto& n : named)
            if (Same(icon.m_Text, n.m_Text))
                return words.Add(n.m_Own[dutch ? 0 : 1]);
        words.Add(icon.m_Text);
    }

    inline constexpr int GroupRoom = 90;   /* zoveel letters past er in dat tekstvak */
    /* "Wisselen: 1 schild, 2 rune, 3 boog, 4 wapen", met de toetsen van deze speler. Leeg : er zit er niet een op een toets. */
    constexpr Words GroupText(const Item& item, const Set& set, bool dutch) {
        Words words;
        const int own = dutch ? 0 : 1;
        for (const char* name : item.m_Names) {
            const Icon* icon = name == nullptr ? nullptr : &set.m_Icons[icon_rules::Find(name, icon_draw::Length(name))];
            if (icon == nullptr || icon->m_Frame == Frame::None)
                continue;
            if (words.m_Length == 0) {
                words.Add(Switching[own]);
                words.Add(": ");
            } else {
                words.Add(", ");
            }
            AddName(words, *icon, dutch);
            words.Add(u' ');
            for (const auto& to : Switches)
                if (Same(to.m_Name, name))
                    words.Add(to.m_Text[own]);
        }
        return words;
    }

    /* Onze eigen tekst voor dit vak ; leeg : die van het spel blijft. */
    constexpr Words OwnText(const Item& item, const Set& set, Tongue tongue, bool bike) {
        Words words;
        if (item.m_Group)
            return GroupText(item, set, tongue == Tongue::Dutch);
        if (const char* text = Say(item, tongue, bike); text != nullptr)
            words.Add(text);
        return words;
    }

    struct Label {
        std::int8_t m_Item = -1;   /* in ItemsOf */
        float m_Wide = 0.0f;       /* breedte van de tekst van het spel ; 0 : hier komt een tekst van ons */

        constexpr bool operator==(const Label&) const = default;
    };
    struct Labels {
        static constexpr int Room = 20;
        Stand m_Stand = Stand::Foot;
        Tongue m_Tongue = Tongue::English;
        bool m_Bike = false;
        Label m_All[Room];
        int m_Count = 0;
        int m_Lines = 0;   /* zoveel rechte lijnstukken heeft het spel op deze bladzijde */

        constexpr void Add(int item, float wide) {
            if (m_Count < Room)
                m_All[m_Count++] = { static_cast<std::int8_t>(item), wide };
        }
        constexpr bool operator==(const Labels&) const = default;
    };

    /* ---- Het plaatje ---- */

    /* Toetsenbord en muis samen in een plaatje van 576 bij 288, een beeldpunt per eenheid. De lijnen en de teksten zijn vlakken van het spel. */
    inline constexpr float Middle = 75.0f, BoardHalf = 82.0f;      /* hoogte van het toetsenbord */
    inline constexpr float LeftEnd = -385.0f, RightEnd = 440.0f;   /* zo breed is er plaats op de bladzijde */
    inline constexpr float RowStep = 21.0f, FirstRow = 17.0f, TextHalf = 9.0f;
    inline constexpr int RowsAbove = 5, RowsBelow = 7;
    constexpr float RowY(bool above, int row) {
        return above ? Middle - BoardHalf - FirstRow - RowStep * static_cast<float>(row) : Middle + BoardHalf + FirstRow + RowStep * static_cast<float>(row);
    }
    constexpr float BoardY(float y) { return y - Middle + 144.0f; }

    /* ---- Toetsenbord ---- */

    struct Place {
        std::uint16_t m_Scan;
        float m_Col, m_Row, m_Wide;   /* linksboven, in toetsen */
    };
    struct Places {
        Place m_All[112] = {};
        int m_Count = 0;
        float m_Wide = 15.0f, m_Rows = 5.0f;

        constexpr void Add(int scan, float col, float row, float wide = 1.0f) { m_All[m_Count++] = { static_cast<std::uint16_t>(scan), col, row, wide }; }
        constexpr void Run(int scan, int count, float col, float row) {
            for (int i = 0; i < count; i++)
                Add(scan + i, col + static_cast<float>(i), row);
        }
        constexpr bool Has(int scan) const {
            for (int i = 0; i < m_Count; i++)
                if (m_All[i].m_Scan == scan)
                    return true;
            return false;
        }
    };

    /* Het gewone stuk, met de rij F-toetsen, de pijlen en het cijferblok alleen als daar iets op zit : zo blijven de toetsen groot. */
    constexpr Places PlacesOf(const std::uint16_t* used, int count) {
        const auto any = [&](const Places& part) {
            for (int i = 0; i < count; i++)
                if (used[i] != 0 && part.Has(used[i]))
                    return true;
            return false;
        };
        Places all;
        const auto put = [&](const Places& part, float col, float row) {
            for (int i = 0; i < part.m_Count; i++)
                all.Add(part.m_All[i].m_Scan, part.m_All[i].m_Col + col, part.m_All[i].m_Row + row, part.m_All[i].m_Wide);
        };
        Places top;
        top.Add(1, 0.0f, 0.0f);
        top.Run(59, 4, 2.0f, 0.0f);
        top.Run(63, 4, 6.5f, 0.0f);
        top.Run(67, 2, 11.0f, 0.0f);
        top.Run(87, 2, 13.0f, 0.0f);
        Places arrows;
        arrows.Add(0x152, 0.0f, 0.0f), arrows.Add(0x147, 1.0f, 0.0f), arrows.Add(0x149, 2.0f, 0.0f);
        arrows.Add(0x153, 0.0f, 1.0f), arrows.Add(0x14f, 1.0f, 1.0f), arrows.Add(0x151, 2.0f, 1.0f);
        arrows.Add(70, 0.0f, 2.0f), arrows.Add(69, 1.0f, 2.0f);     /* Scroll Lock en Pause : eigenlijk een rij hoger dan hier past */
        arrows.Add(0x148, 1.0f, 3.0f);
        arrows.Add(0x14b, 0.0f, 4.0f), arrows.Add(0x150, 1.0f, 4.0f), arrows.Add(0x14d, 2.0f, 4.0f);
        Places pad;
        pad.Add(0x145, 0.0f, 0.0f), pad.Add(0x135, 1.0f, 0.0f), pad.Add(55, 2.0f, 0.0f), pad.Add(74, 3.0f, 0.0f);
        pad.Run(71, 3, 0.0f, 1.0f), pad.Add(78, 3.0f, 1.0f);
        pad.Run(75, 3, 0.0f, 2.0f);
        pad.Run(79, 3, 0.0f, 3.0f), pad.Add(0x11c, 3.0f, 3.0f);
        pad.Add(82, 0.0f, 4.0f, 2.0f), pad.Add(83, 2.0f, 4.0f);
        Places iso;
        iso.Add(86, 0.0f, 0.0f);

        const float row = any(top) ? 1.0f : 0.0f;
        if (row > 0.0f)
            put(top, 0.0f, 0.0f);
        all.Add(41, 0.0f, row), all.Run(2, 12, 1.0f, row), all.Add(14, 13.0f, row, 2.0f);
        all.Add(15, 0.0f, row + 1.0f, 1.5f), all.Run(16, 12, 1.5f, row + 1.0f), all.Add(43, 13.5f, row + 1.0f, 1.5f);
        all.Add(58, 0.0f, row + 2.0f, 1.75f), all.Run(30, 11, 1.75f, row + 2.0f), all.Add(28, 12.75f, row + 2.0f, 2.25f);
        const bool split = any(iso);   /* een toets extra naast de linker Shift, op Europese toetsenborden */
        all.Add(42, 0.0f, row + 3.0f, split ? 1.25f : 2.25f);
        if (split)
            all.Add(86, 1.25f, row + 3.0f);
        all.Run(44, 10, 2.25f, row + 3.0f), all.Add(54, 12.25f, row + 3.0f, 2.75f);
        constexpr std::uint16_t low[] = { 29, 0x15b, 56, 57, 0x138, 0x15c, 0x15d, 0x11d };
        float col = 0.0f;
        for (const auto scan : low) {
            const float wide = scan == 57 ? 6.25f : 1.25f;
            all.Add(scan, col, row + 4.0f, wide);
            col += wide;
        }
        all.m_Rows = 5.0f + row;
        for (const auto* part : { &arrows, &pad })
            if (any(*part)) {
                put(*part, all.m_Wide + 0.35f, row);
                all.m_Wide += part == &arrows ? 3.35f : 4.35f;
            }
        return all;
    }

    /* Zonder regel P (een oudere launcher) : de plek van het teken op een Amerikaans toetsenbord. 0 : weten we niet. */
    constexpr int ScanOf(const char* text) {
        if (text[0] != '\0' && text[1] == '\0') {
            constexpr const char* rows[] = { "1234567890-=", "QWERTYUIOP[]", "ASDFGHJKL;'`", "\\ZXCVBNM,./" };
            constexpr int first[] = { 2, 16, 30, 43 };
            for (int r = 0; r < 4; r++)
                for (int i = 0; rows[r][i] != '\0'; i++)
                    if (rows[r][i] == text[0])
                        return first[r] + i;
        }
        struct Named {
            const char* m_Text;
            int m_Scan;
        };
        constexpr Named named[] = { { "@space", 57 }, { "@shift", 42 }, { "@tab", 15 }, { "@enter", 28 }, { "@back", 14 }, { "@caps", 58 }, { "ESC", 1 },
            { "CTRL", 29 }, { "ALT", 56 }, { "@up", 0x148 }, { "@down", 0x150 }, { "@left", 0x14b }, { "@right", 0x14d } };
        for (const auto& n : named)
            if (Same(text, n.m_Text))
                return n.m_Scan;
        return 0;
    }

    enum class Use : std::uint8_t { Blank, Lit };   /* Lit : er staat uitleg bij */

    struct Cap {
        std::uint16_t m_Scan = 0;
        Use m_Use = Use::Blank;
        std::int8_t m_Slot = -1;   /* wat erop staat */
        std::int8_t m_Row = 0;
        Rect m_At;
    };

    /* Delen van de muis, met hun teken in icon_draw : links, rechts, wiel, zij achter, zij voor, en de hele muis. */
    inline constexpr char Parts[] = { 'l', 'r', 'm', '4', '5', 'o' };
    inline constexpr int PartCount = sizeof(Parts);
    constexpr int PartOf(const Icon& icon) {
        for (int i = 0; icon.m_Frame == Frame::Mouse && i < PartCount; i++)
            if (icon.m_Text[2] == Parts[i])
                return i;
        return -1;
    }

    inline constexpr int MaxCaps = 112;

    struct Board {
        Cap m_Caps[MaxCaps];
        int m_Count = 0;
        Rect m_Plate, m_Mouse;      /* geen muis : breedte 0 */
        Rect m_Parts[PartCount];
        Use m_PartUse[PartCount] = {};
        float m_RowStep = 0.0f, m_ColStep = 0.0f, m_CenterX = 0.0f;   /* m_CenterX : het midden van het plaatje */
        int m_Rows = 0;

        constexpr float PixelX(float x) const { return x - m_CenterX + 288.0f; }

        constexpr int Find(int scan) const {
            for (int i = 0; scan != 0 && i < m_Count; i++)
                if (m_Caps[i].m_Scan == scan)
                    return i;
            return -1;
        }
        /* Een doel : onder MaxCaps een toets, daarboven een deel van de muis. */
        constexpr const Rect& At(int target) const { return target < MaxCaps ? m_Caps[target].m_At : m_Parts[target - MaxCaps]; }
        constexpr void Light(int target) {
            if (target >= MaxCaps)
                m_PartUse[target - MaxCaps] = Use::Lit;
            else
                m_Caps[target].m_Use = Use::Lit;
        }
        constexpr bool Lit(int target) const { return (target < MaxCaps ? m_Caps[target].m_Use : m_PartUse[target - MaxCaps]) == Use::Lit; }
    };

    constexpr int ScanAt(const Set& set, int slot) {
        const auto& icon = set.m_Icons[slot];
        return icon.m_Frame == Frame::Mouse || icon.m_Frame == Frame::None ? 0 : set.m_Scans[slot] != 0 ? set.m_Scans[slot] : ScanOf(icon.m_Text);
    }

    /* Knoppen die op een eigen toets kunnen zitten : zonder de tekens voor een hele stick of een heel kruis, dat zijn er meer. */
    constexpr bool Single(int slot) {
        constexpr const char* many[] = { "LS", "LSh", "RS", "RSh", "RSv", "D", "Dh", "Dv" };
        const char* name = icon_rules::Names[slot].m_Name;
        if (name[0] == 'M' && name[1] != '\0')
            return false;
        for (const char* other : many)
            if (Same(name, other))
                return false;
        return true;
    }

    constexpr float Pad = 4.0f, Gap = 4.0f;   /* rand om de toetsen, ruimte ertussen */

    constexpr Board BoardOf(const Set& set) {
        Board board;
        std::uint16_t used[icon_rules::Count] = {};
        bool mouse = false, sides = false;
        for (int i = 0; i < icon_rules::Count; i++)
            if (Single(i)) {
                sides = sides || set.m_Sides[i] != 0;
                used[i] = static_cast<std::uint16_t>(ScanAt(set, i));
                mouse = mouse || set.m_Sides[i] != 0 || PartOf(set.m_Icons[i]) >= 0;
            }
        const Places places = PlacesOf(used, icon_rules::Count);
        const float left = mouse ? -296.0f : -262.0f, right = sides ? 168.0f : mouse ? 176.0f : 262.0f;
        board.m_CenterX = mouse ? -11.0f : 0.0f;
        board.m_Plate = { (left + right) / 2.0f, Middle, (right - left) / 2.0f, BoardHalf };
        board.m_ColStep = (right - left - 2.0f * Pad + Gap) / places.m_Wide;
        board.m_RowStep = (2.0f * BoardHalf - 2.0f * Pad + Gap) / places.m_Rows;
        board.m_Rows = static_cast<int>(places.m_Rows);
        const float top = Middle - BoardHalf + Pad;
        for (int i = 0; i < places.m_Count; i++) {
            const Place& p = places.m_All[i];
            Cap& cap = board.m_Caps[board.m_Count++];
            cap.m_Scan = p.m_Scan;
            cap.m_Row = static_cast<std::int8_t>(p.m_Row);
            cap.m_At.m_W = (p.m_Wide * board.m_ColStep - Gap) / 2.0f;
            cap.m_At.m_H = (board.m_RowStep - Gap) / 2.0f;
            cap.m_At.m_X = left + Pad + p.m_Col * board.m_ColStep + cap.m_At.m_W;
            cap.m_At.m_Y = top + p.m_Row * board.m_RowStep + cap.m_At.m_H;
            for (int slot = 0; slot < icon_rules::Count && cap.m_Slot < 0; slot++)
                if (used[slot] == p.m_Scan)
                    cap.m_Slot = static_cast<std::int8_t>(slot);
        }
        if (mouse) {
            const float x = 236.0f, h = 60.0f, w = 36.0f, y = Middle, split = y - 0.14f * h;
            board.m_Mouse = { x, y, w, h };
            board.m_Parts[0] = { x - w / 2.0f, (y - h + split) / 2.0f, w / 2.0f, (split - y + h) / 2.0f };
            board.m_Parts[1] = { x + w / 2.0f, (y - h + split) / 2.0f, w / 2.0f, (split - y + h) / 2.0f };
            board.m_Parts[2] = { x, y - 0.52f * h, 5.6f, 0.27f * h };
            board.m_Parts[3] = { x - w, y + 0.30f * h, 4.4f, 0.13f * h };     /* achter : dichter bij de hand */
            board.m_Parts[4] = { x - w, y - 0.02f * h, 4.4f, 0.13f * h };
            board.m_Parts[5] = board.m_Mouse;
        }
        return board;
    }

    /* ---- Lijnen ---- */

    /* Een weg van een toets naar de rand van het toetsenbord, alleen tussen de toetsen door. Daarna gaat hij recht door naar zijn tekst. */
    struct Route {
        static constexpr int Room = 14;
        Point m_Points[Room];
        std::int8_t m_Count = 0;
        std::int8_t m_Label = 0;
        std::uint8_t m_Target = 0;
        bool m_Above = false;
        float m_Cost = 0.0f;

        constexpr float Exit() const { return m_Points[m_Count - 1].m_X; }
        constexpr void Add(float x, float y) {
            if (m_Count > 0 && Abs(m_Points[m_Count - 1].m_X - x) < 0.1f && Abs(m_Points[m_Count - 1].m_Y - y) < 0.1f)
                return;
            const Point* last = m_Points + (m_Count > 1 ? m_Count - 1 : 1);
            if (m_Count > 1 && ((last[0].m_X == x && last[-1].m_X == x) || (last[0].m_Y == y && last[-1].m_Y == y)))
                m_Count--;   /* recht door : een stuk */
            if (m_Count < Room)
                m_Points[m_Count++] = { x, y };
        }
    };

    /* Waar een tekst komt te staan. */
    struct Text {
        bool m_There = false;
        std::int16_t m_Route = -1;   /* -1 : zonder lijn */
        bool m_Named = false;       /* dan staat de naam van de toets ervoor */
        float m_X = 0.0f, m_Y = 0.0f, m_Wide = 0.0f;   /* linkerkant en midden */
    };
    struct Line {
        Point m_From, m_To;
    };

    struct Plan {
        static constexpr int MaxRoutes = 480, PerLabel = 24, Tries = 24;
        static constexpr float Apart = 3.6f, Between = 9.0f, Beside = 6.0f;   /* lijnen uit elkaar, lijnen naast elkaar op weg naar een tekst, tekst naast zijn lijn */
        Board m_Board;
        Labels m_Labels;
        Route m_Routes[MaxRoutes];
        int m_RouteCount = 0;
        float m_Dearest = 0.0f;   /* duurste weg van deze tekst */
        int m_First[Labels::Room + 1] = {};
        std::uint8_t m_Hits[MaxRoutes][MaxRoutes / 4] = {};   /* twee bits : 0 nog niet gekeken, 1 gaat samen, 2 raakt elkaar */
        Text m_Texts[Labels::Room];
        Text m_Best[Labels::Room];
        float m_BestCost = 1e9f;
        static constexpr int OpenRoom = 28;
        float m_Open[6][OpenRoom] = {};   /* openingen tussen de toetsen, per rij */
        int m_OpenCount[6] = {};
        float m_NameWide[Labels::Room] = {};
        int m_Group = -1;                 /* de zin over het wisselen */
        int m_Step = 0;
        std::uint32_t m_Seed = 1;

        constexpr bool Done() const { return m_Step > m_Labels.m_Count + Tries; }

        constexpr const Item& ItemOf(int label) const { return ItemsOf(m_Labels.m_Stand).m_All[m_Labels.m_All[label].m_Item]; }

        /* -1 : zit er niet op. */
        constexpr int TargetOf(const Set& set, int slot) const {
            const int part = PartOf(set.m_Icons[slot]);
            return part >= 0 ? MaxCaps + part : m_Board.Find(ScanAt(set, slot));
        }

        constexpr void Start(const Set& set, const Labels& labels) {
            m_Board = BoardOf(set);
            m_Labels = labels;
            m_RouteCount = m_Step = 0;
            m_Seed = 1;
            m_BestCost = 1e9f;
            m_Group = -1;
            for (auto& row : m_Hits)
                for (auto& hit : row)
                    hit = 0;
            for (int i = 0; i < Labels::Room; i++)
                m_Texts[i] = m_Best[i] = Text {};
            for (int row = 0; row < m_Board.m_Rows; row++) {
                m_OpenCount[row] = 0;
                for (int i = 0; i < m_Board.m_Count; i++)
                    if (const Cap& cap = m_Board.m_Caps[i]; cap.m_Row == row)
                        AddOpening(row, cap.m_At.m_X - cap.m_At.m_W - Gap / 2.0f), AddOpening(row, cap.m_At.m_X + cap.m_At.m_W + Gap / 2.0f);
            }
        }

        /* De wegen van een tekst, en welke toetsen erbij horen. */
        constexpr void Prepare(const Set& set, int i) {
            const Item& item = ItemOf(i);
            m_First[i] = m_RouteCount;
            Text& text = m_Texts[i];
            const bool dutch = m_Labels.m_Tongue == Tongue::Dutch;
            Words name;
            for (const char* of : item.m_Names) {
                const int slot = of == nullptr ? -1 : icon_rules::Find(of, icon_draw::Length(of));
                if (slot < 0 || set.m_Icons[slot].m_Frame == Frame::None)
                    continue;
                const int target = TargetOf(set, slot);
                text.m_There = true;
                if (target >= 0)
                    m_Board.Light(target);
                if (set.m_Sides[slot] != 0)   /* zit ook op een zijknop : daar staat het teken van de toets naast */
                    m_Board.m_PartUse[set.m_Sides[slot] == '4' ? 3 : 4] = Use::Lit;
                if (target >= 0 && !item.m_Group)
                    AddRoutes(i, target);
                if (name.m_Length == 0)
                    AddName(name, set.m_Icons[slot], dutch);
            }
            name.Add(": ");
            m_NameWide[i] = name.Wide(item.m_Small);
            text.m_Wide = m_Labels.m_All[i].m_Wide == 0.0f ? OwnText(item, set, m_Labels.m_Tongue, m_Labels.m_Bike).Wide(item.m_Small) : m_Labels.m_All[i].m_Wide;
            if (item.m_Group)
                m_Group = i;
            m_First[i + 1] = m_RouteCount;
        }

        /* ---- Wegen ---- */

        constexpr bool Free(int row, float x) const {
            for (int i = 0; i < m_Board.m_Count; i++)
                if (const Cap& cap = m_Board.m_Caps[i]; cap.m_Row == row && Abs(x - cap.m_At.m_X) < cap.m_At.m_W + 1.5f)
                    return false;
            return true;
        }
        constexpr void AddOpening(int row, float x) {
            if (x < m_Board.m_Plate.m_X - m_Board.m_Plate.m_W + 1.0f || x > m_Board.m_Plate.m_X + m_Board.m_Plate.m_W - 1.0f || m_OpenCount[row] >= OpenRoom || !Free(row, x))
                return;
            for (int i = 0; i < m_OpenCount[row]; i++)
                if (Abs(m_Open[row][i] - x) < 1.0f)
                    return;
            m_Open[row][m_OpenCount[row]++] = x;
        }
        /* De dichtstbijzijnde openingen in een rij, bij voorkeur boven of onder [from, to]. */
        constexpr int Openings(int row, float from, float to, float (&out)[3]) const {
            int count = 0;
            float far[3] = {};
            for (int i = 0; i < m_OpenCount[row]; i++) {
                const float x = m_Open[row][i], away = Max(Max(from - x, x - to), 0.0f) + 0.01f * Abs(x - (from + to) / 2.0f);
                if (count == 3 && far[2] <= away)
                    continue;
                int at = count < 3 ? count++ : 2;
                for (; at > 0 && far[at - 1] > away; at--)
                    out[at] = out[at - 1], far[at] = far[at - 1];
                out[at] = x, far[at] = away;
            }
            return count;
        }
        constexpr float LaneY(int below) const { return Middle - BoardHalf + Pad - Gap / 2.0f + m_Board.m_RowStep * static_cast<float>(below); }

        constexpr void Keep(const Route& route) {
            /* Hooguit PerLabel per tekst : een duurdere maakt plaats. */
            const int first = m_First[route.m_Label];
            if (m_RouteCount - first < PerLabel && m_RouteCount < MaxRoutes) {
                m_Dearest = m_RouteCount == first ? route.m_Cost : Max(m_Dearest, route.m_Cost);
                m_Routes[m_RouteCount++] = route;
                return;
            }
            int worst = first;
            for (int i = first; i < m_RouteCount; i++)
                if (m_Routes[i].m_Cost > m_Routes[worst].m_Cost)
                    worst = i;
            if (first < m_RouteCount && route.m_Cost < m_Routes[worst].m_Cost)
                m_Routes[worst] = route;
            m_Dearest = 0.0f;
            for (int i = first; i < m_RouteCount; i++)
                m_Dearest = Max(m_Dearest, m_Routes[i].m_Cost);
        }

        constexpr void Through(const Route& so, int row, bool above) {
            if (so.m_Cost > 220.0f || (m_RouteCount - m_First[so.m_Label] >= PerLabel && so.m_Cost >= m_Dearest))
                return;
            if (row < 0 || row >= m_Board.m_Rows) {
                Route route = so;
                route.Add(so.Exit(), above ? Middle - BoardHalf : Middle + BoardHalf);
                return Keep(route);
            }
            const float x = so.Exit(), lane = LaneY(above ? row + 1 : row);
            float at[3] = {};
            const bool first = so.m_Count == 1;
            const Rect key = m_Board.At(so.m_Target);
            const int count = first ? Openings(row, key.m_X - key.m_W + 4.0f, key.m_X + key.m_W - 4.0f, at) : Openings(row, x, x, at);
            for (int i = 0; i < count; i++) {
                Route next = so;
                const float turn = first ? Min(Max(at[i], key.m_X - key.m_W + 4.0f), key.m_X + key.m_W - 4.0f) : x;
                if (first)
                    next.m_Points[0].m_X = turn;
                if (Abs(at[i] - turn) <= 0.5f)
                    at[i] = turn;   /* recht door */
                else {
                    next.Add(turn, lane);
                    next.Add(at[i], lane);
                    next.m_Cost += Abs(at[i] - turn) + 14.0f;
                }
                next.Add(at[i], lane);
                next.m_Cost += 6.0f;
                Through(next, above ? row - 1 : row + 1, above);
            }
        }

        constexpr void AddRoutes(int label, int target) {
            const Rect& at = m_Board.At(target);
            Route route;
            route.m_Label = static_cast<std::int8_t>(label);
            route.m_Target = static_cast<std::uint8_t>(target);
            if (target < MaxCaps) {
                const int row = m_Board.m_Caps[target].m_Row;
                for (const bool above : { true, false }) {
                    route.m_Above = above;
                    route.m_Count = 0;
                    route.m_Cost = 0.0f;
                    route.Add(at.m_X, above ? at.m_Y - at.m_H : at.m_Y + at.m_H);
                    if (above ? row > 0 : row + 1 < m_Board.m_Rows) {
                        Through(route, above ? row - 1 : row + 1, above);
                        for (const float side : { -1.0f, 1.0f }) {   /* of eerst opzij eruit : dan blijft boven de toets plaats voor een buurman */
                            Route out = route;
                            out.m_Count = 0;
                            out.Add(at.m_X + side * at.m_W, at.m_Y);
                            out.Add(at.m_X + side * (at.m_W + Gap / 2.0f), at.m_Y);
                            out.Add(out.Exit(), LaneY(above ? row : row + 1));
                            out.m_Cost = 26.0f;
                            Through(out, above ? row - 1 : row + 1, above);
                        }
                        continue;
                    }
                    for (int shift = -1; shift <= 1; shift++) {   /* aan de rand : overal goed */
                        Route out = route;
                        out.m_Points[0].m_X += static_cast<float>(shift) * Min(at.m_W * 0.6f, 24.0f);
                        out.m_Cost = 2.0f * static_cast<float>(shift * shift);
                        out.Add(out.m_Points[0].m_X, above ? Middle - BoardHalf : Middle + BoardHalf);
                        Keep(out);
                    }
                }
                return;
            }
            const int part = target - MaxCaps;
            if (part == 3 || part == 4) {   /* zijknop : er links uit, en dan naar beneden */
                route.Add(at.m_X - at.m_W, at.m_Y);
                for (int lane = 0; lane < 2; lane++) {
                    Route out = route;
                    out.Add(m_Board.m_Mouse.m_X - m_Board.m_Mouse.m_W - (lane == 0 ? 9.0f : 18.0f), at.m_Y);
                    out.Add(out.Exit(), Middle + BoardHalf);
                    out.m_Cost = 3.0f * static_cast<float>(lane);
                    Keep(out);
                }
                return;
            }
            const bool above = part != 5;
            route.m_Above = above;
            for (int shift = -1; shift <= 1; shift++) {
                Route out = route;
                if (part == 2 && shift != 0)
                    continue;
                const float x = at.m_X + static_cast<float>(shift) * (part == 5 ? 12.0f : 6.0f);
                const float in = above && part != 2 ? 5.0f : 0.0f;   /* de muis is rond */
                out.Add(x, above ? at.m_Y - at.m_H + in : at.m_Y + at.m_H);
                out.Add(x, above ? Middle - BoardHalf : Middle + BoardHalf);
                out.m_Cost = 2.0f * static_cast<float>(shift * shift);
                Keep(out);
            }
        }

        /* Raken ze elkaar ? */
        constexpr bool Touch(const Route& a, const Route& b) const {
            if (a.m_Above == b.m_Above && Abs(a.Exit() - b.Exit()) < Between)
                return true;
            for (int i = 0; i + 1 < a.m_Count; i++)
                for (int k = 0; k + 1 < b.m_Count; k++) {
                    const Point p = a.m_Points[i], q = a.m_Points[i + 1], r = b.m_Points[k], s = b.m_Points[k + 1];
                    if (Min(p.m_X, q.m_X) < Max(r.m_X, s.m_X) + Apart && Max(p.m_X, q.m_X) > Min(r.m_X, s.m_X) - Apart && Min(p.m_Y, q.m_Y) < Max(r.m_Y, s.m_Y) + Apart
                            && Max(p.m_Y, q.m_Y) > Min(r.m_Y, s.m_Y) - Apart)
                        return true;
                }
            return false;
        }
        constexpr bool Hits(int a, int b) {
            if (a > b) {
                const int c = a;
                a = b;
                b = c;
            }
            auto& hit = m_Hits[a][b / 4];
            const int at = b % 4 * 2;
            if ((hit >> at & 3) == 0)
                hit = static_cast<std::uint8_t>(hit | (Touch(m_Routes[a], m_Routes[b]) ? 2 : 1) << at);
            return (hit >> at & 3) == 2;
        }

        /* ---- Rijen ---- */

        /* Een kant : elke lijn met zijn tekst links of rechts ervan. Links van een punt staan alle teksten links, rechts ervan rechts, en zo
           ook bij de muis. Een lijn die langs een tekst zou lopen, krijgt een lagere rij dan die tekst : zo kruist er niets. */
        struct Fan {
            int m_Labels[Labels::Room] = {};
            float m_X[Labels::Room] = {}, m_Wide[Labels::Room] = {};
            bool m_Mouse[Labels::Room] = {}, m_Left[Labels::Room] = {};
            int m_Row[Labels::Room] = {};
            int m_Count = 0;

            constexpr float From(int i) const { return m_Left[i] ? m_X[i] - Beside - m_Wide[i] : m_X[i] + Beside; }
            /* Hoeveel rijen, of 99 : past niet. */
            constexpr int Stack(int rows) {
                for (int i = 0; i < m_Count; i++) {
                    m_Row[i] = 0;
                    if (From(i) < LeftEnd || From(i) + m_Wide[i] > RightEnd)
                        return 99;
                }
                for (int round = 0; round < 40; round++) {
                    bool changed = false;
                    for (int i = 0; i < m_Count; i++)
                        for (int k = 0; k < m_Count; k++) {
                            if (i == k)
                                continue;
                            const float from = From(i), to = from + m_Wide[i], other = From(k);
                            if (m_X[k] > from - 5.0f && m_X[k] < to + 5.0f) {
                                if (m_Row[i] <= m_Row[k])
                                    m_Row[i] = m_Row[k] + 1, changed = true;
                            } else if (k > i && m_Row[i] == m_Row[k] && from < other + m_Wide[k] + 10.0f && to > other - 10.0f && !(m_X[i] > other - 5.0f && m_X[i] < other + m_Wide[k] + 5.0f)) {
                                m_Row[k]++, changed = true;
                            }
                            if (m_Row[i] >= rows || m_Row[k] >= rows)
                                return 99;
                        }
                    if (!changed) {
                        int most = 0;
                        for (int i = 0; i < m_Count; i++)
                            most = m_Row[i] >= most ? m_Row[i] + 1 : most;
                        return most;
                    }
                }
                return 99;
            }
        };
        /* Beste indeling van een kant ; de prijs, hoog als het niet past. */
        constexpr float Settle(Fan& fan, int rows) const {
            for (int i = 1; i < fan.m_Count; i++)   /* van links naar rechts */
                for (int k = i; k > 0 && fan.m_X[k - 1] > fan.m_X[k]; k--) {
                    const auto swap = [](auto& a, auto& b) {
                        const auto c = a;
                        a = b;
                        b = c;
                    };
                    swap(fan.m_X[k], fan.m_X[k - 1]), swap(fan.m_Labels[k], fan.m_Labels[k - 1]), swap(fan.m_Wide[k], fan.m_Wide[k - 1]), swap(fan.m_Mouse[k], fan.m_Mouse[k - 1]);
                }
            int keys = 0;
            while (keys < fan.m_Count && !fan.m_Mouse[keys])
                keys++;
            Fan best = fan;
            float cost = 1e6f;
            for (int a = 0; a <= keys; a++)
                for (int b = keys; b <= fan.m_Count; b++) {
                    for (int i = 0; i < fan.m_Count; i++)
                        fan.m_Left[i] = i < keys ? i < a : i < b;
                    const int most = fan.Stack(rows);
                    if (most > rows)
                        continue;
                    float now = 6.0f * static_cast<float>(most * most);
                    for (int i = 0; i < fan.m_Count; i++)
                        now += 7.0f * static_cast<float>(fan.m_Row[i]);
                    if (now < cost)
                        cost = now, best = fan;
                }
            fan = best;
            return cost;
        }

        /* ---- Kiezen ---- */

        constexpr std::uint32_t Random() {
            m_Seed = m_Seed * 1664525u + 1013904223u;
            return m_Seed >> 8;
        }

        /* Een poging : voor elke tekst een weg, zo dat er niets raakt, en dan de rijen. */
        constexpr void Try() {
            int chosen[Labels::Room] = {}, order[Labels::Room] = {}, count = 0;
            for (int i = 0; i < m_Labels.m_Count; i++) {
                chosen[i] = -1;
                if (m_First[i + 1] > m_First[i])
                    order[count++] = i;
            }
            float extra[MaxRoutes] = {};   /* elke poging valt iets anders uit */
            for (int i = 0; i < m_RouteCount; i++)
                extra[i] = m_Step == m_Labels.m_Count ? 0.0f : static_cast<float>(Random() % 40u);
            const auto price = [&](int label, int route) {
                float cost = m_Routes[route].m_Cost + extra[route];
                for (int k = 0; k < count; k++)
                    if (const int other = order[k]; other != label && chosen[other] >= 0 && Hits(route, chosen[other]))
                        cost += 400.0f;
                return cost;
            };
            for (int round = 0; round < 8; round++) {
                for (int i = count - 1; i > 0; i--) {
                    const int k = static_cast<int>(Random() % static_cast<std::uint32_t>(i + 1)), was = order[i];
                    order[i] = order[k];
                    order[k] = was;
                }
                bool changed = false;
                for (int i = 0; i < count; i++) {
                    const int label = order[i];
                    float best = chosen[label] < 0 ? 1e9f : price(label, chosen[label]) - 0.01f;
                    for (int r = m_First[label]; r < m_First[label + 1]; r++)
                        if (m_Routes[r].m_Cost < best)
                            if (const float cost = price(label, r); cost < best)
                                best = cost, chosen[label] = r, changed = true;
                }
                if (!changed)
                    break;
            }
            /* Wat toch raakt, krijgt geen lijn : dan staat de naam van de toets bij de tekst. Ook als er te veel lijnstukken zijn. */
            float total = 0.0f;
            const auto least = [&](int label) { return Same(ItemOf(label).m_Names[0], "RSp"); };   /* de verrekijker kan het best zonder lijn */
            const auto drop = [&](int label) {
                chosen[label] = -1;
                total += least(label) ? 150.0f : 500.0f;
            };
            for (int i = 0; i < count; i++)
                for (int k = 0; k < i; k++)
                    if (chosen[order[i]] >= 0 && chosen[order[k]] >= 0 && Hits(chosen[order[i]], chosen[order[k]]))
                        drop(least(order[k]) ? order[k] : order[i]);
            for (;;) {
                int lines = 0, most = -1, longest = 0;
                for (int i = 0; i < m_Labels.m_Count; i++)
                    if (chosen[i] >= 0) {
                        const int count = m_Routes[chosen[i]].m_Count + (least(i) && m_Routes[chosen[i]].m_Count > 4 ? 100 : 0);
                        lines += m_Routes[chosen[i]].m_Count - 1;
                        if (count > longest)
                            longest = count, most = i;
                    }
                if (lines <= m_Labels.m_Lines)
                    break;
                drop(most);
            }
            Text texts[Labels::Room];
            for (int i = 0; i < m_Labels.m_Count; i++)
                texts[i] = m_Texts[i];
            int below = 0;
            for (const bool above : { true, false }) {
                const int rows = above ? RowsAbove - (m_Group >= 0 && m_Texts[m_Group].m_There) : RowsBelow - 1;
                Fan fan;
                for (;;) {
                    fan = Fan {};
                    int last = -1;
                    for (int i = 0; i < m_Labels.m_Count; i++)
                        if (chosen[i] >= 0 && m_Routes[chosen[i]].m_Above == above) {
                            fan.m_Labels[fan.m_Count] = i;
                            fan.m_X[fan.m_Count] = m_Routes[chosen[i]].Exit();
                            fan.m_Wide[fan.m_Count] = m_Texts[i].m_Wide;
                            fan.m_Mouse[fan.m_Count++] = m_Routes[chosen[i]].m_Target >= MaxCaps;
                            last = i;
                        }
                    if (const float cost = fan.m_Count == 0 ? 0.0f : Settle(fan, rows); cost < 1e6f) {
                        total += cost;
                        break;
                    }
                    drop(last);   /* te vol */
                }
                for (int k = 0; k < fan.m_Count; k++) {
                    Text& text = texts[fan.m_Labels[k]];
                    text.m_Route = static_cast<std::int16_t>(chosen[fan.m_Labels[k]]);
                    text.m_Named = false;
                    text.m_X = fan.From(k);
                    text.m_Y = RowY(above, fan.m_Row[k]);
                    total += m_Routes[text.m_Route].m_Cost;
                    if (!above && fan.m_Row[k] >= below)
                        below = fan.m_Row[k] + 1;
                }
            }
            if (m_Group >= 0 && texts[m_Group].m_There) {
                Text& group = texts[m_Group];
                float middle = m_Board.m_Plate.m_X;
                middle = Max(Min(middle, RightEnd - group.m_Wide / 2.0f), LeftEnd + group.m_Wide / 2.0f);
                group.m_X = middle - group.m_Wide / 2.0f;
                int row = 0;   /* vlak boven de hoogste tekst */
                for (int i = 0; i < m_Labels.m_Count; i++)
                    while (i != m_Group && texts[i].m_Route >= 0 && m_Routes[texts[i].m_Route].m_Above && texts[i].m_Y < RowY(true, row) + 1.0f)
                        row++;
                group.m_Y = RowY(true, row);
            }
            /* Teksten zonder lijn, achter elkaar in het midden onderaan. */
            for (int i = 0, next = 0; i < m_Labels.m_Count; i = next) {
                float wide = -18.0f;
                for (next = i; next < m_Labels.m_Count; next++)
                    if (Text& text = texts[next]; text.m_There && text.m_Route < 0 && next != m_Group) {
                        const float full = m_Texts[next].m_Wide + m_NameWide[next];
                        if (wide > 0.0f && wide + 18.0f + full > RightEnd - LeftEnd)
                            break;
                        text.m_Named = true;
                        text.m_Wide = full;
                        wide += 18.0f + full;
                    }
                float x = Max(Min(m_Board.m_Plate.m_X, RightEnd - wide / 2.0f), LeftEnd + wide / 2.0f) - wide / 2.0f;
                for (int k = i; k < next; k++)
                    if (texts[k].m_Named) {
                        texts[k].m_X = x;
                        texts[k].m_Y = RowY(false, below < RowsBelow ? below : RowsBelow - 1);
                        x += texts[k].m_Wide + 18.0f;
                    }
                below += wide > 0.0f;
            }
            if (total < m_BestCost) {
                m_BestCost = total;
                for (int i = 0; i < m_Labels.m_Count; i++)
                    m_Best[i] = texts[i];
            }
        }

        constexpr void Step(const Set& set) {
            if (Done())
                return;
            if (m_Step < m_Labels.m_Count)
                Prepare(set, m_Step);
            else
                Try();
            m_Step++;
        }

        /* Alle lijnstukken : each(van, naar, tekst). */
        template <typename Each>
        constexpr void ForLines(Each&& each) const {
            for (int i = 0; i < m_Labels.m_Count; i++) {
                const Text& text = m_Best[i];
                if (text.m_Route < 0)
                    continue;
                const Route& route = m_Routes[text.m_Route];
                for (int k = 0; k + 1 < route.m_Count; k++) {
                    Point a = route.m_Points[k], b = route.m_Points[k + 1];
                    if (k == 0) {   /* een stukje over de toets : dan zie je waar hij bij hoort */
                        const float in = route.m_Target >= MaxCaps ? 0.0f : a.m_X != b.m_X ? 3.0f : 5.0f;
                        if (a.m_X != b.m_X)
                            a.m_X += a.m_X < b.m_X ? -in : in;
                        else
                            a.m_Y += route.m_Above ? in : -in;
                    }
                    if (k + 2 == route.m_Count)   /* en langs zijn tekst */
                        b.m_Y = text.m_Y + (route.m_Above ? -TextHalf : TextHalf);
                    each(a, b, i);
                }
            }
        }
    };

    /* Alles om op de bladzijde te zetten, voor de speldraad. */
    struct Sheet {
        struct Put {
            bool m_Named = false;   /* m_Front komt voor de tekst */
            float m_X = 0.0f, m_Y = 0.0f, m_Wide = 0.0f;   /* linkerkant en midden ; breedte 0 : niets te zeggen */
            Words m_Front, m_Own;   /* m_Own leeg : de tekst van het spel */
        };
        static constexpr int MaxLines = 48;
        Labels m_Labels;
        Put m_Texts[Labels::Room];
        Line m_Lines[MaxLines];
        int m_LineCount = 0;
        float m_CenterX = 0.0f;

        constexpr void Fill(const Plan& plan, const Set& set) {
            m_Labels = plan.m_Labels;
            m_CenterX = plan.m_Board.m_CenterX;
            m_LineCount = 0;
            plan.ForLines([&](Point a, Point b, int) {
                if (m_LineCount < MaxLines)
                    m_Lines[m_LineCount++] = { a, b };
            });
            const bool dutch = m_Labels.m_Tongue == Tongue::Dutch;
            for (int i = 0; i < m_Labels.m_Count; i++) {
                const Text& text = plan.m_Best[i];
                const Item& item = plan.ItemOf(i);
                Put& put = m_Texts[i] = Put {};
                if (!text.m_There)
                    continue;
                put.m_Named = text.m_Named;
                put.m_X = text.m_X;
                put.m_Y = text.m_Y;
                put.m_Wide = text.m_Wide;
                if (m_Labels.m_All[i].m_Wide == 0.0f)
                    put.m_Own = OwnText(item, set, m_Labels.m_Tongue, m_Labels.m_Bike);
                for (const char* name : item.m_Names)
                    if (const Icon* icon = name == nullptr ? nullptr : &set.m_Icons[icon_rules::Find(name, icon_draw::Length(name))];
                            icon != nullptr && icon->m_Frame != Frame::None && text.m_Named && put.m_Front.m_Length == 0) {
                        AddName(put.m_Front, *icon, dutch);
                        put.m_Front.Add(": ");
                    }
            }
        }
    };

    /* Een recht stuk lijn van het spel tussen twee punten, gezien vanuit zijn ouder. anchor : waar zijn plaats zit, 0 midden, 1 begin, 2 eind. */
    struct Laid {
        float m_X = 0.0f, m_Y = 0.0f, m_Turn = 0.0f, m_Scale = 0.0f;   /* y omhoog, zoals het spel */
    };
    struct Parent {
        float m_X = 0.0f, m_Y = 0.0f, m_ScaleX = 1.0f, m_ScaleY = 1.0f;   /* waar de ouder staat */
    };
    constexpr Laid LayLine(const Line& line, const Parent& parent, int anchor, float wide) {
        const float ax = (line.m_From.m_X - parent.m_X) / parent.m_ScaleX, ay = (-line.m_From.m_Y - parent.m_Y) / parent.m_ScaleY;
        const float bx = (line.m_To.m_X - parent.m_X) / parent.m_ScaleX, by = (-line.m_To.m_Y - parent.m_Y) / parent.m_ScaleY;
        const bool up = Abs(ax - bx) < Abs(ay - by);
        const float from = (up ? Min(ay, by) : Min(ax, bx)) - 1.0f, to = (up ? Max(ay, by) : Max(ax, bx)) + 1.0f;   /* de hoeken sluiten */
        const float at = anchor == 0 ? (from + to) / 2.0f : anchor == 1 ? from : to, beside = up ? (ax + bx) / 2.0f : (ay + by) / 2.0f;
        return { up ? beside : at, up ? at : beside, up ? 90.0f : 0.0f, (to - from) / wide };
    }

    /* ---- Tekenen ---- */

    using tip_draw::Scene;

    inline constexpr int PlateLevel = 24, BlankLevel = 58;

    constexpr void DrawMouse(Scene& s, const Board& board, const Set& set) {
        const Rect& m = board.m_Mouse;
        if (m.m_W == 0.0f)
            return;
        using namespace tip_draw;
        const float x = board.PixelX(m.m_X), y = BoardY(m.m_Y), w = m.m_W, h = m.m_H, round = w * 0.92f, split = y - h * 0.14f;
        const auto level = [&](int part) { return board.m_PartUse[part] == Use::Lit ? tip_draw::Cap : BlankLevel + 12; };
        const auto side = [&](int part) {
            const Rect& r = board.m_Parts[part];
            for (int slot = 0; slot < icon_rules::Count; slot++)   /* de toets die hetzelfde doet, staat ernaast */
                if (board.m_PartUse[part] == Use::Lit && set.m_Sides[slot] == (part == 3 ? '4' : '5')) {
                    const float cx = board.PixelX(r.m_X) - r.m_W - 10.5f, cy = BoardY(r.m_Y);
                    s.Box(cx, cy, 8.0f, 8.0f, 2.5f, tip_draw::Cap);
                    s.Text(set.m_Icons[slot].m_Text, cx, cy, 8.0f, 7.0f, tip_draw::CapText);
                }
            if (board.m_PartUse[part] != Use::Blank)
                s.Edged(board.PixelX(r.m_X), BoardY(r.m_Y), r.m_W, r.m_H, 3.0f, 2.5f, PlateLevel, level(part));
        };
        side(3), side(4);     /* de zijknoppen steken uit, onder de rand van de muis */
        s.Box(x, y, w + 3.0f, h + 3.0f, round + 3.0f, PlateLevel);
        s.Box(x, y, w, h, round, BlankLevel + 12);
        s.Piece(x, y, w, h, round, level(0), -1e6f, x, -1e6f, split);
        s.Piece(x, y, w, h, round, level(1), x, 1e6f, -1e6f, split);
        s.Piece(x, y, w, h, round, PlateLevel, -1e6f, 1e6f, split - 1.5f, split + 1.5f);
        s.Piece(x, y, w, h, round, PlateLevel, x - 1.5f, x + 1.5f, -1e6f, split);
        const Rect& wheel = board.m_Parts[2];
        s.Edged(board.PixelX(wheel.m_X), BoardY(wheel.m_Y), wheel.m_W, wheel.m_H, 8.0f, 3.0f, PlateLevel, level(2));
        side(3), side(4);
        if (board.m_PartUse[5] != Use::Blank)
            s.Text("@arrows", x, y + h * 0.40f, h * 0.42f, w, tip_draw::Cap);
    }

    /* Op het cijferblok staat alleen het teken : waar de toets zit, zie je al. */
    constexpr const char* CapText(const Cap& cap, const Set& set) {
        const char* text = set.m_Icons[cap.m_Slot].m_Text;
        const bool number = text[0] == 'N' && text[1] == 'U' && text[2] == 'M' && text[3] != '\0';
        return cap.m_Scan == 0x11c ? "@enter" : number ? text + 3 : text;
    }

    /* Toetsenbord en muis. Alleen toetsen met uitleg zijn wit en hebben een letter. */
    constexpr void DrawBoard(Scene& s, const Plan& plan, const Set& set) {
        s.Clear();
        const Board& board = plan.m_Board;
        const auto box = [&](const Rect& r, float round, int level) { s.Box(board.PixelX(r.m_X), BoardY(r.m_Y), r.m_W, r.m_H, round, level); };
        box(board.m_Plate, 9.0f, PlateLevel);
        for (int i = 0; i < board.m_Count; i++)
            if (board.m_Caps[i].m_Use != Use::Lit)
                box(board.m_Caps[i].m_At, 4.0f, BlankLevel);
        DrawMouse(s, board, set);
        for (int i = 0; i < board.m_Count; i++)
            if (const Cap& cap = board.m_Caps[i]; cap.m_Use == Use::Lit) {
                const float x = board.PixelX(cap.m_At.m_X), y = BoardY(cap.m_At.m_Y), half = cap.m_At.m_H, wide = cap.m_At.m_W;
                s.Box(x, y, wide, half, 4.0f, tip_draw::CapSide);
                s.Box(x, y - 1.2f, wide, half - 1.2f, 4.0f, tip_draw::Cap);
                s.Text(CapText(cap, set), x, y - 0.8f, Min(half, wide * 1.15f), wide * 0.86f, tip_draw::CapText);
            }
    }

    /* Het spel leest deze plaatjes lineair en toont ze als sRGB : zo komt een grijs er weer uit zoals we het bedoelen. */
    constexpr std::uint8_t Linear(std::uint8_t level) {
        const float v = static_cast<float>(level) / 255.0f, w = (v + 0.055f) / 1.055f;
        const float to = v <= 0.04045f ? v / 12.92f : w * w * (0.2f + 0.8f * icon_draw::Root(w));   /* w tot de 2,4e, hooguit een stap ernaast */
        return static_cast<std::uint8_t>(to * 255.0f + 0.5f);
    }

}
