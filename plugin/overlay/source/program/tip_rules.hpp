#pragma once

/*
 * Welk plaatje hoort er bij een uitleg van het spel, voor het apparaat van deze speler ? De knoppen komen van icon_rules.hpp, de tekeningen van
 * tip_draw.hpp. Geen spelcode : tools/test_tip_rules.cpp.
 */
#include "icon_rules.hpp"
#include "tip_draw.hpp"
#include "tip_panes.hpp"

#include <cstdint>
#include <initializer_list>

namespace coop::tip_rules {

    using icon_draw::Frame;
    using icon_draw::Icon;
    using icon_draw::Same;
    using icon_rules::Set;
    using tip_draw::Frames;
    using tip_draw::Style;
    using icon_draw::Max;

    /* De plaatjes van het spel die we vervangen, in de volgorde van tip_draw::Sizes. */
    inline constexpr const char* Names[tip_draw::Sheets] = { "Nt_GamePadIllustSnn_00^f", "Nt_GamePadIllustSnn_01^f", "Nt_GamePadIllustSnn_02^f",
        "Nt_GamePadIllustSnn_03^f", "Nt_NNillust_00^f", "Nt_NNillust_01^f" };

    /* Naam van de losse knop bij elk frame ; nullptr : een stick of het kruis, zie tip_draw::Moves. */
    inline constexpr const char* Buttons[Frames] = { "ZL", "L", "ZR", "R", "A", "B", "X", "Y", "P", "M", nullptr, "Du", "Dd", "Dl", "Dr", nullptr, nullptr,
        nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, "LSp", nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, "RSp", nullptr, nullptr };

    /* Het vlak dat bij dat frame oplicht. */
    inline constexpr const char* Groups[Frames] = { "N_ZL_00", "N_L_00", "N_ZR_00", "N_R_00", "N_A_00", "N_B_00", "N_X_00", "N_Y_00", "N_Plus_00", "N_Minus_00",
        "N_Juji_00", "N_Ue_00", "N_Sita_00", "N_Left_00", "N_Right_00", "N_Joge_00", "N_Sayu_00", "N_Lstick_Up_00", "N_Lstick_Down_00", "N_Lstick_Left_00",
        "N_Lstick_Right_00", "N_Lstick_UD_00", "N_Lstick_LR_00", "N_Lstick_Push_00", "N_Rstick_Up_00", "N_Rstick_Down_00", "N_Rstick_Left_00",
        "N_Rstick_Right_00", "N_Rstick_UD_00", "N_Rstick_LR_00", "N_Rstick_Push_00", "N_Lstick_00", "N_Rstick_00" };

    constexpr Icon IconOf(const Set& set, const char* name) {
        const int slot = icon_rules::Find(name, icon_draw::Length(name));
        return slot >= 0 ? set.m_Icons[slot] : Icon {};
    }

    enum class Device : std::uint8_t {
        Game,       /* niets weten : alles zoals het spel het tekent */
        Moved,      /* een controller van Nintendo met omgezette knoppen : plaatje van het spel, maar de goede knop licht op */
        Xbox, PlayStation, Keys,
    };

    constexpr Device DeviceOf(const Set& set, bool keys) {
        if (!set.m_Known)
            return Device::Game;
        if (keys)
            return Device::Keys;
        Device device = Device::Game;
        for (const auto& icon : set.m_Icons) {
            if (icon.m_Frame == Frame::None)
                continue;
            for (const char* text : { "@cross", "@circle", "@square", "@tri", "@share", "L1", "L2", "L3", "R1", "R2", "R3" })
                if (Same(icon.m_Text, text))
                    return Device::PlayStation;
            for (const char* text : { "LB", "RB", "LT", "RT", "@view" })
                if (Same(icon.m_Text, text))
                    device = Device::Xbox;
            if (device == Device::Game)
                device = Device::Moved;
        }
        return device;
    }

    /* Op deze knop van de controller zit de knop die het spel bedoelt : het frame waarbij die plek oplicht. -1 : staat niet in de tekening. */
    constexpr int FrameOf(const Set& set, int frame) {
        if (frame < 0 || frame >= Frames || Buttons[frame] == nullptr)
            return frame;   /* bewegen gaat altijd met de stick of het kruis zelf */
        const int slot = icon_rules::Find(Buttons[frame], icon_draw::Length(Buttons[frame]));
        const Icon& icon = set.m_Icons[slot];
        if (icon.m_Frame == Frame::None)
            return frame;
        switch (set.m_Places[slot]) {
            case 'r': return 4;
            case 'd': return 5;
            case 'u': return 6;
            case 'l': return 7;
            default: break;
        }
        struct Place {
            const char* m_Text;
            int m_Frame;
        };
        constexpr Place places[] = { { "LT", 0 }, { "L2", 0 }, { "ZL", 0 }, { "LB", 1 }, { "L1", 1 }, { "L", 1 }, { "RT", 2 }, { "R2", 2 }, { "ZR", 2 }, { "RB", 3 },
            { "R1", 3 }, { "R", 3 }, { "@menu", 8 }, { "+", 8 }, { "@view", 9 }, { "@share", 9 }, { "-", 9 }, { "@up", 11 }, { "@down", 12 }, { "@left", 13 },
            { "@right", 14 }, { "LS", 23 }, { "L3", 23 }, { "RS", 30 }, { "R3", 30 } };
        for (const auto& place : places)
            if (Same(icon.m_Text, place.m_Text))
                return place.m_Frame;
        return -1;
    }

    /* Welk van de vier plaatjes het spel bij een frame neemt, en een frame bij elk plaatje. */
    constexpr int ViewOf(int frame) {
        return frame < 2 ? 0 : frame < 4 ? 1 : frame < 9 ? 2 : frame < 24 ? 3 : frame == 31 ? 3 : 2;
    }

    /* Hoe een plaatje van een uitleg erbij moet staan. */
    struct Look {
        int m_Frame = 0;
        bool m_Light = true;

        constexpr bool operator==(const Look&) const = default;
    };

    /* frame : wat het spel koos. */
    constexpr Look LookOf(Device device, const Set& set, int frame) {
        Look look;
        look.m_Frame = frame;
        if (device == Device::Game || device == Device::Keys || frame < 0 || frame >= Frames)
            return look;         /* de toetsen staan op de bladen van het spel zelf ; waar precies, zegt PaneAt */
        if (const int to = FrameOf(set, frame); to >= 0)
            look.m_Frame = to;
        else
            look.m_Light = false;
        return look;
    }

    /* De toetsen van een stick of het kruis : boven, onder, links, rechts. */
    constexpr void SidesOf(const Set& set, char stick, Icon (&sides)[4]) {
        constexpr const char* names[3][4] = { { "LSu", "LSd", "LSl", "LSr" }, { "RSu", "RSd", "RSl", "RSr" }, { "Du", "Dd", "Dl", "Dr" } };
        for (int i = 0; i < 4; i++)
            sides[i] = IconOf(set, names[stick == 'L' ? 0 : stick == 'R' ? 1 : 2][i]);
    }

    constexpr tip_draw::Keys KeysOf(const Set& set) {
        tip_draw::Keys keys;
        for (int i = 0; i < 10; i++)
            keys.m_Buttons[i] = IconOf(set, Buttons[i]);
        keys.m_Buttons[10] = IconOf(set, "LSp");
        keys.m_Buttons[11] = IconOf(set, "RSp");
        SidesOf(set, 'L', keys.m_Left);
        SidesOf(set, 'R', keys.m_Right);
        SidesOf(set, 'D', keys.m_Cross);
        return keys;
    }

    /* Een van de vier plaatjes ; het overzicht tekent key_board.hpp. */
    constexpr void DrawKeys(tip_draw::Scene& scene, const Set& set, int sheet) { tip_draw::DrawKeySheet(scene, KeysOf(set), sheet); }

    /* De blauwe stip van het spel, als streepje onder de letter : om (x, y) in beeldpunten, zo breed en zo hoog. */
    constexpr tip_panes::At BarAt(int frame, float x, float y, float width, float height) {
        const float wide = frame < 4 ? 64.0f : frame == 8 || frame == 9 ? 19.0f : frame == 23 || frame == 30 ? 24.0f : 16.0f;
        const float high = frame == 0 || frame == 2 ? 32.0f : frame == 1 || frame == 3 ? 24.0f : wide;
        return { (x - 114.0f) / 1.5f, (114.0f - y) / 1.5f, width / 1.5f / wide, height / 1.5f / high };
    }

    /* Onze controllers : L en ZL staan waar het spel ze heeft, de rest waar de knop echt zit. */
    constexpr tip_panes::At PadPaneAt(const tip_panes::Pane& pane, Style style) {
        using tip_panes::Part;
        const int frame = pane.m_Frame;
        if (frame < 4) {
            const float x = 114.0f + 1.5f * pane.m_At.m_X;
            return pane.m_Part != Part::Mark ? pane.m_At : frame == 0 || frame == 2 ? BarAt(frame, x, 98.0f, 46.0f, 8.0f) : BarAt(frame, x, 138.0f, 60.0f, 13.0f);
        }
        const float px = pane.m_At.m_X, py = pane.m_At.m_Y;
        const bool all = frame == 10 || frame == 15 || frame == 16;   /* de stippen van het hele kruis : elk op zijn eigen knop */
        const auto at = tip_draw::PadSpotOf(style, all ? py > -40.0f ? 11 : py < -42.0f ? 12 : px < 0.0f ? 13 : 14 : frame);
        const float x = (at.m_X - 114.0f) / 1.5f, y = (114.0f - at.m_Y) / 1.5f;
        switch (pane.m_Part) {
            case Part::Ring: {
                const bool stick = frame >= 17;
                const float scale = 0.8f * (stick ? at.m_Half + 5.0f : Max(at.m_Half * 1.6f, 19.0f)) / (stick ? 43.0f : 32.0f);
                return { x, y, scale, scale };
            }
            case Part::Arrows: {
                const float scale = (at.m_Half + 17.0f) / 69.0f;
                return { x, y, scale, scale };
            }
            case Part::Push: return { x, y + 14.5f, pane.m_At.m_ScaleX, pane.m_At.m_ScaleY };
            /* De stip zou de letter bedekken : een streepje eronder. Op het kruis en op een stick staat geen letter. */
            default: return frame < 8 ? BarAt(frame, at.m_X, at.m_Y + at.m_Half + 5.0f, 22.0f, 6.0f) : frame < 10 ? BarAt(frame, at.m_X, at.m_Y + at.m_Half + 4.5f, 18.0f, 6.0f)
                : tip_panes::At { x, y, pane.m_At.m_ScaleX, pane.m_At.m_ScaleY };
        }
    }

    /* Waar een vlak van het spel moet staan. De cirkel knippert, de stip en de pijlen blijven staan. Bij een toetsenbord schuift alles naar de toets. */
    constexpr tip_panes::At PaneAt(const tip_panes::Pane& pane, Device device, const Set& set) {
        using tip_panes::Part;
        const int frame = pane.m_Frame;
        if (device == Device::Xbox || device == Device::PlayStation)
            return PadPaneAt(pane, device == Device::Xbox ? Style::Xbox : Style::PlayStation);
        if (device != Device::Keys)
            return pane.m_At;
        tip_draw::Spot at = tip_draw::Spots[frame];
        const auto move = tip_draw::Moves[frame];
        float ring = at.m_Half * 1.6f, arrows = 0.0f;   /* straal van de cirkel ; schaal van de pijlen */
        if (move.m_Stick == 'D') {    /* de stippen van het hele kruis : elk op zijn eigen toets */
            const float x = pane.m_At.m_X, y = pane.m_At.m_Y;
            at = tip_draw::Spots[y > -40.0f ? 11 : y < -42.0f ? 12 : x < 0.0f ? 13 : 14];
        } else if (move.m_Stick != 0) {
            Icon sides[4];
            SidesOf(set, move.m_Stick, sides);
            if (sides[0].m_Frame == Frame::Mouse) {
                ring = at.m_Half;
                arrows = 1.0f;
            } else {
                ring = move.m_On == 15 ? at.m_Half * 1.15f : 0.0f;   /* links en rechts : pijlen naast de toetsen zeggen genoeg */
                arrows = (at.m_Half + 19.0f) / 69.0f;
                for (int i = 0; i < 4; i++)
                    if (move.m_On == 1 << i) {   /* een kant op : de cirkel om die ene toets, met de pijl erbuiten */
                        at = tip_draw::SideSpot(move.m_Stick == 'L', i);
                        ring = at.m_Half * 1.6f;
                        arrows = 0.62f;
                    }
            }
        }
        const float x = (at.m_X - 114.0f) / 1.5f, y = (114.0f - at.m_Y) / 1.5f;
        switch (pane.m_Part) {
            case Part::Ring: {
                const float scale = 0.8f * ring / (frame < 4 ? 55.0f : frame >= 17 ? 43.0f : 32.0f);   /* zo groot zijn ze in het spel */
                return { x, y, scale, scale };
            }
            case Part::Arrows: return { x, y, arrows, arrows };
            case Part::Push: return { x, y + at.m_Half / 1.5f - 5.0f, 0.6f, 0.6f };
            default: return BarAt(frame, at.m_X, at.m_Y + at.m_Half * 0.74f, at.m_Half * 1.15f, at.m_Half * 0.22f);
        }
    }

    /* Zoveel plaatjes heeft een uitleg ; code : eerste getal van zijn rij in de tabel van het spel (main+0x1727e30). */
    constexpr int ImagesOf(std::uint32_t code) { return code < 3 ? static_cast<int>(code) + 1 : code == 3 ? 4 : code == 4 ? 3 : 0; }

    /* ---- Klein bewaren ---- */

    /* Een rij is een 0 (gelijk aan de rij erboven) of stukjes van drie bytes : hoeveel punten, hoe licht, hoe dicht. Zo is een tekening
       tien keer zo klein als het plaatje zelf. -1 : past niet. */
    constexpr int PackRow(const std::uint8_t* row, const std::uint8_t* above, int width, std::uint8_t* out, int room) {
        const auto same = [](const std::uint8_t* a, const std::uint8_t* b, int bytes) {
            for (int i = 0; i < bytes; i++)
                if (a[i] != b[i])
                    return false;
            return true;
        };
        if (above != nullptr && same(row, above, 2 * width)) {
            if (room < 1)
                return -1;
            out[0] = 0;
            return 1;
        }
        int used = 0;
        for (int x = 0; x < width;) {
            int run = 1;
            while (run < 255 && x + run < width && row[2 * (x + run)] == row[2 * x] && row[2 * (x + run) + 1] == row[2 * x + 1])
                run++;
            if (used + 3 > room)
                return -1;
            out[used++] = static_cast<std::uint8_t>(run);
            out[used++] = row[2 * x];
            out[used++] = row[2 * x + 1];
            x += run;
        }
        return used;
    }

    /* row staat er nog in van de rij erboven. */
    constexpr const std::uint8_t* UnpackRow(const std::uint8_t* in, int width, std::uint8_t* row) {
        if (*in == 0)
            return in + 1;
        for (int x = 0; x < width; in += 3)
            for (int run = in[0]; run > 0 && x < width; run--, x++) {
                row[2 * x] = in[1];
                row[2 * x + 1] = in[2];
            }
        return in;
    }

    /* Zo ligt een plaatje van twee bytes per punt in het geheugen ; per stukje van acht punten aan elkaar. */
    inline constexpr int Block = 16;
    constexpr std::uint32_t Address(int x, int y, int width) { return icon_rules::Swizzle(x, y, width, 2, Block); }
    constexpr std::uint32_t Bytes(tip_draw::Size size) { return static_cast<std::uint32_t>((size.m_W * 2 + 63) / 64 * 512 * Block * ((size.m_H + 8 * Block - 1) / (8 * Block))); }

}
