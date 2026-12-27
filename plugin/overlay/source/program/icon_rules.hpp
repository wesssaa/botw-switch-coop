#pragma once

/*
 * Regels van de launcher over de knopplaatjes (net_probe.cpp leest ze op icon_port, alleen 127.0.0.1) en waar elk plaatje staat.
 * Geen spelcode : tools/test_icon_rules.cpp.
 *
 *   I pad NAAM=VPTEKST ...   zo ziet de controller eruit ; zonder iets erachter : laat alles zoals het spel het tekent
 *   I kb NAAM=VPTEKST ...    zo heten de toetsen en muisknoppen
 *   T 0 of T 1               er is nu geen / wel een toets of muisknop van het spel ingedrukt ; ook als teken van leven
 *   P NAAM=SCANCODE ...      na de I-regels, voor de T : de toets op het toetsenbord bij NAAM (decimaal, de tweede helft 256 hoger). Een
 *                            muisknop staat er niet in, en is er geen enkele toets, dan komt de regel niet.
 *   S<n> <regel>            dezelfde regels I kb en P, voor situatie n (situation_rules.hpp) : daar doen de toetsen iets anders. Na de P.
 * In « I kb » kan NAAM2=m-@m4 of m-@m5 staan : de knop zit ook op die zijknop van de muis.
 * De I-regels na een T horen bij elkaar en vervangen alles van daarvoor : alleen « I pad » is iemand zonder toetsenbord.
 * NAAM : knop van de Switch (Names). V : vorm, r rond, s schouder, k toets, m muis. P : plek van de knop op de controller, u d l r,
 * of - als dat niets zegt. TEKST : hooguit zeven tekens, zie icon_draw.hpp. Een regel die we niet kennen, telt niet.
 */
#include "icon_draw.hpp"
#include "situation_rules.hpp"

#include <cstdint>
#include <initializer_list>

namespace coop::icon_rules {

    using icon_draw::Frame;
    using icon_draw::Icon;

    /* Volgorde van de knoptekens in het lettertype External_00 (cel = plek in het blad, vijf per rij, eerste rij onderaan). */
    struct Name {
        const char* m_Name;
        std::int8_t m_Cells[2];   /* -1 : geen */
        std::int8_t m_Big;        /* plaatje in Common (BigNames), -1 : geen */
    };
    inline constexpr Name Names[] = {
        { "A", { 0, -1 }, 0 }, { "B", { 1, -1 }, 1 }, { "X", { 2, -1 }, 2 }, { "Y", { 3, -1 }, 3 },
        { "L", { 4, -1 }, 4 }, { "R", { 5, -1 }, -1 }, { "ZL", { 6, -1 }, 5 }, { "ZR", { 7, -1 }, -1 },
        { "P", { 11, -1 }, -1 }, { "M", { 12, -1 }, -1 },
        /* linker- en rechterstick : bewegen, een kant op, links en rechts (h), op en neer (v), indrukken (p) */
        { "LS", { 26, -1 }, 7 }, { "LSu", { 15, -1 }, 6 }, { "LSd", { 13, -1 }, -1 }, { "LSl", { 23, -1 }, -1 }, { "LSr", { 21, -1 }, -1 },
        { "LSh", { 17, -1 }, -1 }, { "LSp", { 19, -1 }, -1 },
        { "RS", { 27, -1 }, -1 }, { "RSu", { 16, -1 }, -1 }, { "RSd", { 14, -1 }, -1 }, { "RSl", { 24, -1 }, -1 }, { "RSr", { 22, -1 }, -1 },
        { "RSh", { 18, -1 }, -1 }, { "RSv", { 25, -1 }, -1 }, { "RSp", { 20, -1 }, -1 },
        { "D", { 9, -1 }, -1 }, { "Du", { 28, -1 }, -1 }, { "Dd", { 29, -1 }, -1 }, { "Dl", { 30, -1 }, -1 }, { "Dr", { 31, -1 }, -1 },
        { "Dh", { 33, -1 }, -1 }, { "Dv", { 32, -1 }, -1 },
        /* Handelingen van de launcher zelf : bogen kiezen, en fluiten tijdens het rennen. */
        { "BW", { -1, -1 }, -1 }, { "WR", { -1, -1 }, -1 },
        /* De rechterstick in een menu, als de muis daar de keuze opschuift : dan is het een toets. Geen eigen plek in het blad ; InMenu zet
           ze op die van RS. */
        { "MRSu", { -1, -1 }, -1 }, { "MRSd", { -1, -1 }, -1 }, { "MRSl", { -1, -1 }, -1 }, { "MRSr", { -1, -1 }, -1 },
        { "MRSh", { -1, -1 }, -1 }, { "MRSv", { -1, -1 }, -1 },
        /* A en B in de hulpbalk van een menu, met ernaast de muisknop die daar hetzelfde doet. Twee pijltjes die het spel daar niet gebruikt
           (e083 en e08f), want in een tekstvak van de balk past maar een teken. */
        { "MA", { 36, -1 }, -1 }, { "MB", { 48, -1 }, -1 },
    };
    inline constexpr int Count = sizeof(Names) / sizeof(Names[0]);
    inline constexpr const char* BigNames[] = { "Nt_KeyTexA_00^d", "Nt_KeyTexB_00^d", "Nt_KeyTexX_00^d", "Nt_KeyTexY_00^d",
        "Nt_KeyTexL_00^d", "Nt_KeyTexZL_00^d", "Nt_KeyTexLSt_00^d", "Nt_KeyTexLSt_01^d" };
    inline constexpr int BigCount = sizeof(BigNames) / sizeof(BigNames[0]);

    struct Set {
        bool m_Known = false;
        Icon m_Icons[Count];
        char m_Places[Count] = {};   /* 'u' 'd' 'l' 'r', anders 0 */
        char m_Sides[Count] = {};    /* '4' of '5' : zit ook op die zijknop van de muis */
        std::uint16_t m_Scans[Count] = {};   /* toets op het toetsenbord, 0 : geen of niet bekend */

        constexpr bool operator==(const Set&) const = default;
    };

    struct State {
        Set m_Pad, m_Keys;
        bool m_Down = false;
        bool m_Group = false;   /* de vorige regel was ook een I-regel, of een P */
        bool m_Scanned = false; /* deze groep had een P. Tot die er is, gelden de toetsen van de vorige : dezelfde regels komen elke seconde */
    };

    constexpr int Find(const char* name, int length) {
        for (int i = 0; i < Count; i++) {
            const char* have = Names[i].m_Name;
            int n = 0;
            while (n < length && have[n] != '\0' && have[n] == name[n])
                n++;
            if (n == length && have[n] == '\0')
                return i;
        }
        return -1;
    }

    /* Achter de P. Telt alleen vlak na de I-regels waar hij bij hoort. */
    constexpr bool ParseScans(const char* p, const char* end, State& state) {
        if (!state.m_Group)
            return false;
        state.m_Scanned = true;
        for (auto& scan : state.m_Keys.m_Scans)
            scan = 0;
        while (p < end) {
            if (*p == ' ') {
                p++;
                continue;
            }
            const char* word = p;
            while (p < end && *p != ' ' && *p != '=')
                p++;
            const int slot = Find(word, static_cast<int>(p - word));
            int scan = 0;
            bool number = p + 1 < end && *p == '=';
            for (p += p < end && *p == '='; p < end && *p != ' '; p++) {
                number = number && *p >= '0' && *p <= '9';
                if (number && scan < 1000)
                    scan = 10 * scan + (*p - '0');
            }
            if (slot >= 0 && number && scan < 512)
                state.m_Keys.m_Scans[slot] = static_cast<std::uint16_t>(scan);
        }
        return true;
    }

    /* [line, end) zonder de nieuwe regel. false : niet voor ons, en dan is er niets veranderd. */
    constexpr bool ParseLine(const char* line, const char* end, State& state) {
        if (end > line && end[-1] == '\r')
            end--;
        if (end - line == 3 && line[0] == 'T' && line[1] == ' ' && (line[2] == '0' || line[2] == '1')) {
            state.m_Down = line[2] == '1';
            if (state.m_Group && !state.m_Scanned)
                for (auto& scan : state.m_Keys.m_Scans)
                    scan = 0;
            state.m_Group = false;
            return true;
        }
        const auto starts = [&](const char* word) {
            const char* p = line;
            for (; *word != '\0'; word++, p++)
                if (p >= end || *p != *word)
                    return false;
            return p == end || *p == ' ';
        };
        if (starts("P"))
            return ParseScans(line + 1, end, state);
        const bool pad = starts("I pad"), keys = !pad && starts("I kb");
        if (!pad && !keys)
            return false;
        Set set;
        set.m_Known = true;
        const char* p = line + (pad ? 5 : 4);
        while (p < end) {
            if (*p == ' ') {
                p++;
                continue;
            }
            const char* word = p;
            while (p < end && *p != ' ')
                p++;
            const char* equal = word;
            while (equal < p && *equal != '=')
                equal++;
            const int called = static_cast<int>(equal - word);
            const bool also = keys && called > 1 && word[called - 1] == '2';   /* ook op een zijknop */
            const int slot = Find(word, called - also);
            const int length = static_cast<int>(p - equal) - 3;   /* achter "=VP" */
            if (slot < 0 || length < 1 || length > 7)
                continue;   /* een nieuwere launcher kent misschien meer namen */
            Icon icon;
            switch (equal[1]) {
                case 'r': icon.m_Frame = Frame::Round; break;
                case 's': icon.m_Frame = Frame::Shoulder; break;
                case 'k': icon.m_Frame = Frame::Key; break;
                case 'm': icon.m_Frame = Frame::Mouse; break;
                default: break;
            }
            for (int i = 0; i < length; i++)
                icon.m_Text[i] = equal[3 + i];
            if (!icon_draw::Drawable(icon))
                continue;
            if (also) {
                if (icon.m_Frame == Frame::Mouse && icon.m_Text[1] == 'm' && (icon.m_Text[2] == '4' || icon.m_Text[2] == '5'))
                    set.m_Sides[slot] = icon.m_Text[2];
                continue;
            }
            set.m_Icons[slot] = icon;
            const char place = equal[2];
            set.m_Places[slot] = place == 'u' || place == 'd' || place == 'l' || place == 'r' ? place : '\0';
        }
        if (keys)
            for (int i = 0; i < Count; i++)
                set.m_Scans[i] = state.m_Keys.m_Scans[i];
        if (!state.m_Group) {
            state.m_Pad = Set {};
            Set none;
            for (int i = 0; i < Count; i++)   /* « I kb » kan ook na « I pad » komen */
                none.m_Scans[i] = state.m_Keys.m_Scans[i];
            state.m_Keys = none;
            state.m_Scanned = false;
        }
        state.m_Group = true;
        (pad ? state.m_Pad : state.m_Keys) = set;
        return true;
    }

    /* Alles van de launcher : de gewone toetsen, en per situatie een eigen set. */
    struct Book {
        State m_Main;
        State m_Own[situation::Kinds];   /* 0 blijft leeg */

        constexpr bool Parse(const char* line, const char* end) {
            if (end - line > 3 && line[0] == 'S' && line[1] >= '1' && line[1] < '0' + situation::Kinds && line[2] == ' ' && line[3] != 'T')
                return ParseLine(line + 3, end, m_Own[line[1] - '0']);
            if (!ParseLine(line, end, m_Main))
                return false;
            if (line[0] == 'T')
                for (int i = 1; i < situation::Kinds; i++) {
                    const bool fresh = m_Own[i].m_Group;
                    ParseLine(line, end, m_Own[i]);
                    if (!fresh && m_Group)   /* de launcher noemt deze situatie niet meer */
                        m_Own[i] = State {};
                }
            m_Group = line[0] != 'T';
            return true;
        }
        /* De set voor deze situatie ; heeft de launcher er geen, dan de gewone. */
        constexpr const Set& For(situation::Kind kind) const {
            const auto& own = m_Own[static_cast<int>(kind)].m_Keys;
            return kind != situation::Kind::Normal && own.m_Known ? own : m_Main.m_Keys;
        }

    private:
        bool m_Group = false;
    };

    /* Bladzijde Systeem terwijl Link rijdt : het spel legt daar het rijden uit, dus de toetsen van de situatie. Maar in de hulpbalk onderaan (MA
       en MB) gelden de gewone. */
    constexpr Set WhileRiding(const Set& own, const Set& menu) {
        Set set = own;
        for (const char* name : { "MA", "MB" })
            set.m_Icons[Find(name, 2)] = menu.m_Icons[Find(name, 2)];
        return set;
    }

    /* ---- Waarmee speelt deze speler nu ? ---- */

    /* Een toets die Ryujinx doorgeeft, ziet het spel net eerder of later dan de launcher hem meldt. Een druk telt daarom pas als die van
       een controller als er vlak ervoor en vlak erna geen toets gemeld is. */
    struct Active {
        static constexpr std::uint64_t ApartMs = 150;
        bool m_Keys = true;                  /* de launcher stuurt alleen allebei als het toetsenbord vooraan staat */
        std::uint64_t m_KeyMs = 0, m_PadMs = 0;   /* laatste toets ; eerste druk die misschien van een controller is, 0 : geen */

        constexpr void Key(std::uint64_t now) {
            m_Keys = true;
            m_KeyMs = now;
            m_PadMs = 0;
        }
        constexpr void Press(std::uint64_t at) {
            if (m_PadMs == 0 && at > m_KeyMs + ApartMs)
                m_PadMs = at;
        }
        constexpr void Look(std::uint64_t now) {
            if (m_PadMs == 0 || now < m_PadMs + ApartMs)
                return;
            m_Keys = false;
            m_PadMs = 0;
        }

        /* Elke ronde. down : er is een toets van het toetsenbord ingedrukt, pressed : laatste keer dat de controller van Ryujinx iets had (die
           toets zit daar ook in). Zolang hij vast is telt de tijd door : loslaten is dus geen druk van een controller. */
        constexpr void Step(bool down, std::uint64_t pressed, std::uint64_t now) {
            if (down)
                Key(now);
            else if (pressed != 0)
                Press(pressed);
            Look(now);
        }
    };

    constexpr const Set& Wanted(const State& state, const Active& active) {
        return state.m_Keys.m_Known && (active.m_Keys || !state.m_Pad.m_Known) ? state.m_Keys : state.m_Pad;
    }

    /* ---- De rechterstick in een menu ---- */

    /* System : de rest van het menu ; het overzicht van de knoppen gaat daar over het spelen. */
    enum class Place { Play, System, Bag, Map };

    /* Met de muis kijk je rond, maar in een menu schuift de muis de keuze op (mouse_menu_rules.hpp). In de tas is het wiel de vorige of
       volgende categorie (het spel zet daar RS neer), op de kaart zoomt het. Link draaien (RSh) doet de muis niet : dat is een toets (MRS*),
       en is die er niet, dan blijft het teken van het spel staan. Zonder muis verandert er niets. */
    constexpr Set InMenu(const Set& keys, Place place) {
        Set set = keys;
        if (place == Place::Play || !icon_draw::Same(keys.m_Icons[Find("RS", 2)].m_Text, "@mouse"))
            return set;
        for (int i = 0; i < 2; i++)
            if (const Icon& icon = keys.m_Icons[i]; icon.m_Frame == Frame::Key)   /* A en B staan vooraan */
                set.m_Icons[Find(i == 0 ? "MA" : "MB", 2)] = icon;
        if (place == Place::System)
            return set;
        constexpr Icon Wheel { Frame::Mouse, "@mm" };
        set.m_Icons[Find("RS", 2)] = Wheel;
        constexpr const char* From[] = { "MRSu", "MRSd", "MRSv", "MRSl", "MRSr", "MRSh" };
        for (int i = 0; i < 6; i++)
            set.m_Icons[Find(From[i] + 1, 3)] = place == Place::Map && i < 3 ? Wheel : keys.m_Icons[Find(From[i], 4)];
        return set;
    }

    /* De drie bladzijden van het pauzemenu staan naast elkaar en schuiven : welke is in beeld ? false : niet zeker, of een andere. */
    struct Page {
        bool m_Found = false, m_Visible = false;
        float m_X = 0.0f;
    };
    constexpr bool OnSystem(const Page& bag, const Page& system) {
        const auto far = [](float x) { return x < 0.0f ? -x : x; };
        return bag.m_Found && system.m_Found && system.m_Visible && (!bag.m_Visible || far(system.m_X) + 200.0f < far(bag.m_X));
    }

    /* ---- De vier knoppen in een ruit ---- */

    /* Het spel tekent een actie als vier rondjes met een grote knop op de plek van A (r), B (d), X (u) of Y (l) van een Switch. */
    struct Diamond {
        char m_Places[4] = { 'r', 'd', 'u', 'l' };    /* van A, B, X en Y ; '-' : geen ruit, dit is geen van de vier knoppen */
        char m_Letters[4] = { 'A', 'B', 'X', 'Y' };   /* op r, d, u en l ; 0 : geen letter ; 1..4 : een teken van PlayStation (WideOf) */

        constexpr bool operator==(const Diamond&) const = default;
    };
    static_assert(sizeof(Diamond) == 8);

    constexpr int PlaceIndex(char place) { return place == 'r' ? 0 : place == 'd' ? 1 : place == 'u' ? 2 : place == 'l' ? 3 : -1; }

    /* Driehoek, rondje, kruis en vierkant zitten in het gewone lettertype van het spel (NormalS_00, nagekeken in Font.sarc op 27-12-2026). */
    inline constexpr const char* Signs[] = { "@tri", "@circle", "@cross", "@square" };
    constexpr char LetterOf(const char* text) {
        for (int i = 0; i < 4; i++)
            if (icon_draw::Same(text, Signs[i]))
                return static_cast<char>(i + 1);
        return text[0] != '\0' && text[1] == '\0' ? text[0] : '\0';
    }
    constexpr char16_t WideOf(char letter) {
        constexpr char16_t Wide[] = { 0, 0x25b3, 0x25cb, 0x00d7, 0x25a1 };
        return letter >= 0 && letter <= 4 ? Wide[static_cast<int>(letter)] : static_cast<char16_t>(letter);
    }

    constexpr Diamond DiamondOf(const Set& set) {
        Diamond d;
        if (!set.m_Known)
            return d;
        bool own[4] = {};
        for (int i = 0; i < 4; i++) {   /* A, B, X en Y staan vooraan in Names */
            if (set.m_Icons[i].m_Frame == Frame::None)
                continue;
            d.m_Places[i] = PlaceIndex(set.m_Places[i]) >= 0 ? set.m_Places[i] : '-';
            if (const int at = PlaceIndex(d.m_Places[i]); at >= 0) {
                own[at] = true;
                d.m_Letters[at] = LetterOf(set.m_Icons[i].m_Text);
            }
        }
        /* Op een plek waar we niets van weten, klopt de letter van de Switch alleen als die knop zelf ook onveranderd is. */
        for (int at = 0; at < 4; at++)
            if (!own[at] && set.m_Icons[at].m_Frame != Frame::None)
                d.m_Letters[at] = '\0';
        return d;
    }

    /* ---- Beeldpunten op hun plek ---- */

    /* Zo liggen beeldpunten (of blokken van 4 bij 4) van `bytes` groot in een plaatje van de Switch ; zie gob_addr in build_coop_layout.py. */
    constexpr std::uint32_t Swizzle(std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t bytes, std::uint32_t blockHeight) {
        const std::uint32_t gobs = (width * bytes + 63) / 64;
        const std::uint32_t bx = x * bytes;
        const std::uint32_t gob = (y / (8 * blockHeight)) * 512 * blockHeight * gobs + (bx / 64) * 512 * blockHeight + (y % (8 * blockHeight) / 8) * 512;
        return gob + ((bx % 64) / 32) * 256 + ((y % 8) / 2) * 64 + ((bx % 32) / 16) * 32 + (y % 2) * 16 + (bx % 16);
    }

    /* Groot plaatje : 48 bij 48, een byte per punt. */
    inline constexpr int BigSize = 48, BigBytes = 0x1000, BigBlock = 8;
    constexpr std::uint32_t BigAddress(int x, int y) { return Swizzle(x, y, BigSize, 1, BigBlock); }
    constexpr void DrawBig(icon_draw::IconScene& scene, const Icon& icon) { icon_draw::DrawIcon(scene, icon, 24.0f, 24.0f, 21.0f); }

    /* Blad van het lettertype : 256 bij 1024, blokken van 4 bij 4 (BC4), en het staat op zijn kop. */
    inline constexpr int SheetW = 256, SheetH = 1024, SheetBytes = 0x20000, SheetBlock = 16, Cell = 50, CellStep = 51, CellsPerRow = 5;
    constexpr std::uint32_t SheetAddress(int blockX, int blockY) { return Swizzle(blockX, blockY, SheetW / 4, 8, SheetBlock); }
    struct CellAt {
        int m_X, m_Y;   /* linksboven, in het rechtop gezette blad */
    };
    constexpr CellAt CellPlace(int cell) { return { 1 + CellStep * (cell % CellsPerRow), 1 + CellStep * (cell / CellsPerRow) }; }

    /* Midden van het teken in zijn cel : de stap van een stick is breder dan die van een letterknop (CWDH van het lettertype). */
    constexpr float CellMiddle(int cell) {
        return cell == 11 || cell == 12 ? 13.0f : cell == 4 || cell == 5 ? 15.5f : cell < 8 ? 14.75f : 17.0f;
    }
    /* MA en MB : samen 36 punten breed, dus kleiner ; de balk toont ze zoveel groter dat de toets weer even groot is als de andere. */
    inline constexpr char16_t PairSigns[] = { 0xe083, 0xe08f };
    /* De CMAP van het lettertype van het spel (External_00, 1.9.0) voor dat stuk : e083 is cel 36, en zo door tot e091. */
    constexpr int CellOf(char16_t sign) { return sign >= 0xe083 && sign <= 0xe091 ? 36 + (sign - 0xe083) : -1; }
    static_assert(CellOf(PairSigns[0]) == Names[Find("MA", 2)].m_Cells[0] && CellOf(PairSigns[1]) == Names[Find("MB", 2)].m_Cells[0]);
    /* Welke van de twee er nu zijn : bit 0 voor MA, bit 1 voor MB. */
    constexpr int PairMask(const Set& set) {
        return (set.m_Icons[Find("MA", 2)].m_Frame != Frame::None ? 1 : 0) | (set.m_Icons[Find("MB", 2)].m_Frame != Frame::None ? 2 : 0);
    }
    inline constexpr float PairScale = 1.25f, PairAside = 6.0f;   /* zoveel naar rechts, dan staat de toets op zijn oude plek */
    constexpr void DrawCell(icon_draw::IconScene& scene, const Icon& icon, int cell) {
        if (cell == 36 || cell == 48) {
            icon_draw::DrawIcon(scene, icon, 11.8f, 24.5f, 11.2f);
            return icon_draw::DrawMouse(scene, cell == 36 ? "@ml" : "@mr", 29.6f, 24.5f, 9.4f);
        }
        icon_draw::DrawIcon(scene, icon, CellMiddle(cell), 24.5f, cell == 11 || cell == 12 ? 12.5f : 14.0f);
    }

    /* Een blok BC4 : twee uiterste waarden en 16 keer drie bits. */
    constexpr void DecodeBlock(const std::uint8_t* in, std::uint8_t* out) {
        int pal[8] = { in[0], in[1], 0, 0, 0, 0, 0, 255 };
        if (in[0] > in[1])
            for (int i = 0; i < 6; i++)
                pal[2 + i] = ((6 - i) * in[0] + (i + 1) * in[1]) / 7;
        else
            for (int i = 0; i < 4; i++)
                pal[2 + i] = ((4 - i) * in[0] + (i + 1) * in[1]) / 5;
        std::uint64_t bits = 0;
        for (int i = 0; i < 6; i++)
            bits |= static_cast<std::uint64_t>(in[2 + i]) << (8 * i);
        for (int i = 0; i < 16; i++)
            out[i] = static_cast<std::uint8_t>(pal[(bits >> (3 * i)) & 7]);
    }

    constexpr void EncodeBlock(const std::uint8_t* in, std::uint8_t* out) {
        int high = 0, low = 255;
        for (int i = 0; i < 16; i++) {
            high = in[i] > high ? in[i] : high;
            low = in[i] < low ? in[i] : low;
        }
        out[0] = static_cast<std::uint8_t>(high);
        out[1] = static_cast<std::uint8_t>(low);
        std::uint64_t bits = 0;
        if (high != low)
            for (int i = 0; i < 16; i++) {
                /* 0 is de hoogste, 1 de laagste, 2..7 ertussen van hoog naar laag */
                const int step = ((high - in[i]) * 14 + (high - low)) / (2 * (high - low));
                const std::uint64_t index = step <= 0 ? 0 : step >= 7 ? 1 : static_cast<std::uint64_t>(step + 1);
                bits |= index << (3 * i);
            }
        for (int i = 0; i < 6; i++)
            out[2 + i] = static_cast<std::uint8_t>(bits >> (8 * i));
    }

}
