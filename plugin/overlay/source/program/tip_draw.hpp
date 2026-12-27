#pragma once

/*
 * Zelfgetekende plaatjes voor de uitleg van het spel ("zo wissel je van wapen") : een stuk controller, of de toets van die uitleg. Geen
 * merklogo's en geen plaatje uit het spel. De knoppen staan op dezelfde plekken als in het plaatje dat we vervangen, want het spel licht
 * ze zelf op. Alleen rekenen, geen spelcode : tools/test_tip_rules.cpp.
 *
 * Een tekening is een rij vormen die over elkaar gaan, in beeldpunten van het plaatje (y naar beneden). Per punt twee bytes : hoe licht,
 * en hoe dicht.
 */
#include "icon_draw.hpp"

#include <cstdint>

namespace coop::tip_draw {

    using icon_draw::Icon;
    using icon_draw::Max;
    using icon_draw::Min;

    using Scene = icon_draw::SceneOf<1000>;

    /* ---- Controllers ---- */

    enum class Style : std::uint8_t { None, Xbox, PlayStation };

    /* Zo groot zijn de plaatjes : vier stukken controller, en het overzicht van voren en van achteren. */
    struct Size {
        int m_W, m_H;
    };
    inline constexpr int Views = 4, Sheets = 6;
    inline constexpr Size Sizes[Sheets] = { { 228, 228 }, { 228, 228 }, { 228, 228 }, { 228, 228 }, { 576, 288 }, { 576, 100 } };

    inline constexpr int Edge = 18, Rim = 118, Body = 205, Button = 44, Ring = 90, Sign = 238;

    constexpr void Face(Scene& s, char place, Style style, float x, float y, float r) {
        s.Disc(x, y, r, Edge);
        s.Disc(x, y, r - 1.5f, Button);
        const char* text = style == Style::PlayStation ? place == 'd' ? "@cross" : place == 'r' ? "@circle" : place == 'l' ? "@square" : "@tri"
                                                       : place == 'd' ? "A" : place == 'r' ? "B" : place == 'l' ? "X" : "Y";
        s.Text(text, x, y, r * 0.86f, r * 0.7f, Sign);
    }
    constexpr void Faces(Scene& s, Style style, float x, float y, float step, float r) {
        Face(s, 'u', style, x, y - step, r);
        Face(s, 'l', style, x - step, y, r);
        Face(s, 'r', style, x + step, y, r);
        Face(s, 'd', style, x, y + step, r);
    }
    constexpr void Small(Scene& s, const char* text, float x, float y, float r) {
        s.Disc(x, y, r, Edge);
        s.Disc(x, y, r - 1.0f, Button);
        s.Text(text, x, y, r, r, Sign);
    }
    constexpr void Trigger(Scene& s, const char* text, float x, float y, float halfW, float halfH, float round, float aside = 0.0f) {
        s.Edged(x, y, halfW, halfH, round, 2.0f, Edge, Button);
        s.Text(text, x + aside, y, halfH * 0.95f, halfW * 0.7f, Sign);
    }

    /* Waar de knoppen zitten. De lijnen van het overzicht (pad_sheet.hpp) en de cirkels van de uitleg (tip_rules.hpp) gaan naar deze plekken. */
    struct At {
        float m_X, m_Y;
    };
    struct Whole {
        At m_Stick, m_Cross, m_Share, m_Faces, m_Look, m_Menu;
    };

    /* De twee controllers, nagemeten op foto's recht van voren (27-12-2026). Alles in breedtes van de controller : 1 is zo breed als hij is,
       x vanaf het midden, y vanaf de bovenkant van het lijf. Breedte x hoogte : DualShock 4 162 x 98 mm, Xbox 153 x 102 mm. */
    namespace play {
        constexpr float High = 98.0f / 162.0f;
        constexpr auto Body = icon_draw::SmoothBoth({ { 0.0f, 0.026f }, { 0.160f, 0.026f }, { 0.212f, 0.028f }, { 0.250f, 0.014f }, { 0.300f, 0.004f },
            { 0.352f, 0.012f }, { 0.383f, 0.034f }, { 0.408f, 0.076f }, { 0.432f, 0.136f }, { 0.457f, 0.228f }, { 0.479f, 0.340f }, { 0.494f, 0.440f },
            { 0.500f, 0.505f }, { 0.487f, 0.558f }, { 0.449f, 0.594f }, { 0.392f, High }, { 0.337f, 0.593f }, { 0.300f, 0.556f }, { 0.279f, 0.510f },
            { 0.254f, 0.440f }, { 0.236f, 0.396f }, { 0.200f, 0.386f }, { 0.100f, 0.385f }, { 0.0f, 0.385f } });
        constexpr auto Rim = Body.Grown(0.0075f);
        constexpr Whole Parts { { -0.159f, 0.298f }, { -0.312f, 0.169f }, { -0.203f, 0.074f }, { 0.312f, 0.169f }, { 0.159f, 0.298f }, { 0.203f, 0.074f } };
        /* Een knop van het kruisje : recht aan de buitenkant, een punt naar het midden. */
        constexpr auto Petal = icon_draw::Smooth({ { -0.021f, -0.080f }, { 0.0f, -0.081f }, { 0.021f, -0.080f }, { 0.0265f, -0.074f }, { 0.0265f, -0.055f },
            { 0.024f, -0.040f }, { 0.012f, -0.026f }, { 0.0f, -0.016f }, { -0.012f, -0.026f }, { -0.024f, -0.040f }, { -0.0265f, -0.055f }, { -0.0265f, -0.074f } });
        constexpr auto Turned(int way) {
            auto out = Petal;
            for (auto& p : out.m_Points)
                p = way == 0 ? p : way == 1 ? icon_draw::Point { p.m_X, -p.m_Y } : way == 2 ? icon_draw::Point { p.m_Y, p.m_X } : icon_draw::Point { -p.m_Y, p.m_X };
            return out;
        }
        constexpr decltype(Petal) Petals[4] = { Turned(0), Turned(1), Turned(2), Turned(3) };
    }
    namespace xbox {
        constexpr float High = 102.0f / 153.0f;
        constexpr auto Body = icon_draw::SmoothBoth({ { 0.0f, 0.022f }, { 0.100f, 0.022f }, { 0.168f, 0.023f }, { 0.232f, 0.028f }, { 0.300f, 0.052f },
            { 0.362f, 0.092f }, { 0.402f, 0.150f }, { 0.432f, 0.230f }, { 0.460f, 0.325f }, { 0.484f, 0.430f }, { 0.499f, 0.530f }, { 0.493f, 0.598f },
            { 0.464f, 0.648f }, { 0.425f, High }, { 0.383f, 0.652f }, { 0.340f, 0.606f }, { 0.296f, 0.548f }, { 0.252f, 0.503f }, { 0.200f, 0.482f },
            { 0.100f, 0.478f }, { 0.0f, 0.478f } });
        constexpr auto Rim = Body.Grown(0.0075f);
        constexpr Whole Parts { { -0.258f, 0.186f }, { -0.132f, 0.344f }, { -0.075f, 0.180f }, { 0.262f, 0.186f }, { 0.132f, 0.344f }, { 0.075f, 0.180f } };
        /* De knoppen op de schouder volgen de ronding van het lijf. */
        constexpr auto Bumper = icon_draw::Smooth({ { 0.150f, 0.030f }, { 0.158f, 0.004f }, { 0.190f, -0.006f }, { 0.250f, -0.002f }, { 0.310f, 0.018f },
            { 0.362f, 0.050f }, { 0.396f, 0.092f }, { 0.404f, 0.125f }, { 0.380f, 0.130f }, { 0.300f, 0.080f }, { 0.220f, 0.050f } });
        constexpr auto Trigger = icon_draw::Smooth({ { 0.196f, 0.020f }, { 0.200f, -0.030f }, { 0.226f, -0.054f }, { 0.270f, -0.052f }, { 0.316f, -0.028f },
            { 0.346f, 0.010f }, { 0.350f, 0.050f }, { 0.270f, 0.040f } });
        constexpr auto BumperRim = Bumper.Grown(0.0055f);
        constexpr auto TriggerRim = Trigger.Grown(0.0055f);
    }

    /* Een hele controller : (x, y) is het midden van de bovenkant van zijn lijf, w zijn breedte in beeldpunten. */
    constexpr void PadStick(Scene& s, float x, float y, float w, float bowl, float cap) {
        s.Disc(x, y, bowl * w, Rim);
        s.Disc(x, y, (bowl - 0.0065f) * w, Body - 40);
        s.Disc(x, y, cap * w, Edge);
        s.Disc(x, y, (cap - 0.0045f) * w, Button + 16);
        s.Disc(x, y, cap * 0.69f * w, Edge + 14);
        s.Disc(x, y, (cap * 0.69f - 0.0035f) * w, Button + 6);
    }
    constexpr void DrawPlay(Scene& s, float x, float y, float w) {
        const auto at = [&](At p) { return At { x + p.m_X * w, y + p.m_Y * w }; };
        const auto& parts = play::Parts;
        for (const float side : { -1.0f, 1.0f }) {   /* L2 en R2 achter L1 en R1 */
            s.Edged(x + side * 0.305f * w, y - 0.012f * w, 0.050f * w, 0.040f * w, 0.026f * w, 0.0055f * w, Edge, Button);
            s.Edged(x + side * 0.303f * w, y + 0.012f * w, 0.061f * w, 0.030f * w, 0.018f * w, 0.0055f * w, Edge, Button + 34);
        }
        const At left = at(parts.m_Stick), right = at(parts.m_Look);
        s.Fill(play::Rim, x, y, w, w, Rim);
        for (const At p : { left, right })
            s.Disc(p.m_X, p.m_Y, 0.1035f * w, Rim);
        s.Fill(play::Body, x, y, w, w, Body);
        for (const At p : { left, right })
            s.Disc(p.m_X, p.m_Y, 0.096f * w, Body);
        s.Edged(x, y + 0.115f * w, 0.158f * w, 0.083f * w, 0.014f * w, 0.0055f * w, Rim, Body - 34);   /* touchpad */
        const At cross = at(parts.m_Cross), faces = at(parts.m_Faces);
        for (const At p : { cross, faces }) {
            s.Disc(p.m_X, p.m_Y, 0.1165f * w, Rim + 44);
            s.Disc(p.m_X, p.m_Y, 0.1125f * w, Body - 14);
        }
        for (const auto& petal : play::Petals)
            s.Fill(petal, cross.m_X, cross.m_Y, w, w, Button);
        Faces(s, Style::PlayStation, faces.m_X, faces.m_Y, 0.074f * w, 0.0325f * w);
        for (const At p : { left, right })
            PadStick(s, p.m_X, p.m_Y, w, 0.0915f, 0.066f);
        for (const At p : { at(parts.m_Share), at(parts.m_Menu) })
            s.Box(p.m_X, p.m_Y, 0.0135f * w, 0.0255f * w, 0.0135f * w, Button);
        s.Disc(x, y + 0.308f * w, 0.025f * w, Rim);
        s.Disc(x, y + 0.308f * w, 0.0205f * w, Button + 30);
        for (int i = 0; i < 9; i++)   /* luidspreker */
            s.Disc(x + (i < 5 ? static_cast<float>(i - 2) : static_cast<float>(i) - 6.5f) * 0.0175f * w, y + (i < 5 ? 0.232f : 0.246f) * w, 0.0045f * w, Rim);
    }
    constexpr void DrawXbox(Scene& s, float x, float y, float w) {
        const auto at = [&](At p) { return At { x + p.m_X * w, y + p.m_Y * w }; };
        const auto& parts = xbox::Parts;
        for (const float side : { -w, w }) {
            s.Fill(xbox::TriggerRim, x, y, side, w, Edge);
            s.Fill(xbox::Trigger, x, y, side, w, Button);
            s.Fill(xbox::BumperRim, x, y, side, w, Edge);
            s.Fill(xbox::Bumper, x, y, side, w, Button + 34);
        }
        s.Fill(xbox::Rim, x, y, w, w, Rim);
        s.Fill(xbox::Body, x, y, w, w, Body);
        const At cross = at(parts.m_Cross), faces = at(parts.m_Faces);
        for (const At p : { at(parts.m_Stick), at(parts.m_Look) })
            PadStick(s, p.m_X, p.m_Y, w, 0.0835f, 0.0645f);
        s.Disc(cross.m_X, cross.m_Y, 0.083f * w, Rim);
        s.Disc(cross.m_X, cross.m_Y, 0.0765f * w, Body - 40);
        s.Box(cross.m_X, cross.m_Y, 0.0715f * w, 0.0235f * w, 0.007f * w, Button);
        s.Box(cross.m_X, cross.m_Y, 0.0235f * w, 0.0715f * w, 0.007f * w, Button);
        Faces(s, Style::Xbox, faces.m_X, faces.m_Y, 0.069f * w, 0.0355f * w);
        Small(s, "@view", at(parts.m_Share).m_X, at(parts.m_Share).m_Y, 0.0235f * w);
        Small(s, "@menu", at(parts.m_Menu).m_X, at(parts.m_Menu).m_Y, 0.0235f * w);
        s.Box(x, y + 0.232f * w, 0.024f * w, 0.0145f * w, 0.0145f * w, Button);
        s.Disc(x, y + 0.081f * w, 0.040f * w, Rim);
        s.Disc(x, y + 0.081f * w, 0.0345f * w, Body + 28);
    }

    /* Een van de vier plaatjes van een uitleg : de helft van dezelfde controller, van dichtbij. */
    struct Close {
        float m_X, m_Y, m_W;   /* midden van de bovenkant van het lijf, en de breedte */
    };
    constexpr Close CloseOf(Style style, bool right) {
        const bool ps = style == Style::PlayStation;
        const float w = ps ? 400.0f : 378.0f, aside = (ps ? 0.30f : 0.25f) * w;
        return { right ? 114.0f - aside : 114.0f + aside, 30.0f, w };
    }
    constexpr void DrawFront(Scene& s, Style style, bool right) {
        const Close at = CloseOf(style, right);
        if (style == Style::PlayStation)
            DrawPlay(s, at.m_X, at.m_Y, at.m_W);
        else
            DrawXbox(s, at.m_X, at.m_Y, at.m_W);
    }
    /* Van achteren en van boven, voor de schouderknoppen. right : gespiegeld. */
    constexpr void DrawBack(Scene& s, Style style, bool right) {
        const auto at = [right](float x) { return right ? 228.0f - x : x; };
        const bool ps = style == Style::PlayStation;
        const float w = 390.0f, x = at(ps ? 216.0f : 205.0f), y = ps ? 104.0f : 97.0f;
        if (ps) {
            s.Fill(play::Rim, x, y, w, w, Rim);
            s.Fill(play::Body, x, y, w, w, Body);
        } else {
            s.Fill(xbox::Rim, x, y, w, w, Rim);
            s.Fill(xbox::Body, x, y, w, w, Body);
        }
        s.Box(x, y + 0.10f * w, 0.20f * w, 0.055f * w, 8.0f, Body - 22);
        Trigger(s, right ? ps ? "R2" : "RT" : ps ? "L2" : "LT", at(99.0f), 85.0f, 36.0f, 20.0f, 15.0f);
        Trigger(s, right ? ps ? "R1" : "RB" : ps ? "L1" : "LB", at(94.5f), 119.0f, 40.0f, 11.0f, 10.0f);
    }
    /* Waar een knop in zo'n plaatje staat, bij elk frame van het spel vanaf 4 (Frames), en hoe groot hij is (half). */
    struct PadSpot {
        float m_X, m_Y, m_Half;
    };
    constexpr PadSpot PadSpotOf(Style style, int frame) {
        const bool ps = style == Style::PlayStation, right = frame < 9 || (frame >= 24 && frame != 31);
        const Close at = CloseOf(style, right);
        const Whole& parts = ps ? play::Parts : xbox::Parts;
        const auto spot = [&](At p, float dx, float dy, float half) { return PadSpot { at.m_X + (p.m_X + dx) * at.m_W, at.m_Y + (p.m_Y + dy) * at.m_W, half * at.m_W }; };
        const float face = ps ? 0.074f : 0.069f, way = ps ? 0.053f : 0.048f;
        if (frame < 8)   /* A rechts, B onder, X boven, Y links */
            return spot(parts.m_Faces, frame == 4 ? face : frame == 7 ? -face : 0.0f, frame == 5 ? face : frame == 6 ? -face : 0.0f, ps ? 0.0325f : 0.0355f);
        if (frame < 10)
            return spot(frame == 8 ? parts.m_Menu : parts.m_Share, 0.0f, 0.0f, ps ? 0.0255f : 0.0235f);
        if (frame < 17)
            return spot(parts.m_Cross, frame == 13 ? -way : frame == 14 ? way : 0.0f, frame == 11 ? -way : frame == 12 ? way : 0.0f, 0.0265f);
        return spot(right ? parts.m_Look : parts.m_Stick, 0.0f, 0.0f, ps ? 0.0915f : 0.0835f);
    }

    /* Het overzicht : de hele controller met zijn schouderknoppen erbovenop. */
    inline constexpr At WholeAt { 288.0f, 26.0f };
    constexpr float WholeWide(Style style) { return style == Style::PlayStation ? 418.0f : 379.0f; }
    constexpr void DrawWhole(Scene& s, Style style) {
        if (style == Style::PlayStation)
            DrawPlay(s, WholeAt.m_X, WholeAt.m_Y, WholeWide(style));
        else
            DrawXbox(s, WholeAt.m_X, WholeAt.m_Y, WholeWide(style));
    }
    constexpr void DrawTop(Scene&, Style) {}   /* leeg : alles staat al op het vooraanzicht */

    constexpr void DrawPad(Scene& s, Style style, int sheet) {
        s.Clear();
        switch (sheet) {
            case 0: return DrawBack(s, style, false);
            case 1: return DrawBack(s, style, true);
            case 2: return DrawFront(s, style, true);
            case 3: return DrawFront(s, style, false);
            case 4: return DrawWhole(s, style);
            default: return DrawTop(s, style);
        }
    }

    /* ---- Toetsenbord en muis ---- */

    inline constexpr int Cap = 240, CapSide = 150, CapText = 24, Plain = 74, PlainEdge = 46, PlainText = 150;

    /* Een toets, met de zijkant eronder. on : dit is de toets waar het om gaat. */
    constexpr void Key(Scene& s, const char* text, float x, float y, float halfW, float halfH, bool on) {
        const float round = Min(halfH * 0.32f, 14.0f), side = Max(halfH * 0.14f, 1.5f);
        s.Box(x, y + side, halfW + 2.0f, halfH + 2.0f, round + 2.0f, on ? Edge : PlainEdge - 20);
        s.Box(x, y + side, halfW, halfH, round, on ? CapSide : PlainEdge);
        s.Box(x, y - side * 0.4f, halfW, halfH - side * 0.4f, round, on ? Cap : Plain);
        if (text != nullptr && text[0] != '\0')
            s.Text(text, x, y - side * 0.4f, halfH * 0.82f, halfW * 0.84f, on ? CapText : PlainText);
    }

    /* Muis om (x, y) ; which : 'l' 'r' 'm' '4' '5' is de knop waar het om gaat, 0 : de hele muis. */
    constexpr void Mouse(Scene& s, char which, float x, float y, float halfH) {
        const float halfW = halfH * 0.68f, round = halfW * 0.92f, split = y - halfH * 0.14f, gap = Max(halfH * 0.03f, 1.0f);
        const int body = which == '\0' ? Cap : Plain + 40;
        s.Box(x, y, halfW + 3.0f, halfH + 3.0f, round + 3.0f, Edge);
        s.Box(x, y, halfW, halfH, round, body);
        if (which == 'l' || which == 'r')
            s.Piece(x, y, halfW, halfH, round, Cap, which == 'l' ? -1e6f : x, which == 'l' ? x : 1e6f, -1e6f, split);
        s.Piece(x, y, halfW, halfH, round, Edge, -1e6f, 1e6f, split - gap, split + gap);
        s.Piece(x, y, halfW, halfH, round, Edge, x - gap, x + gap, -1e6f, split);
        s.Box(x, y - halfH * 0.5f, halfH * 0.15f, halfH * 0.27f, halfH * 0.15f, Edge);
        s.Box(x, y - halfH * 0.5f, halfH * 0.10f, halfH * 0.22f, halfH * 0.10f, which == 'm' ? 255 : Ring);
        if (which == 'm') {
            s.Box(x, y - halfH * 0.5f, halfH * 0.19f, halfH * 0.31f, halfH * 0.19f, Edge);
            s.Box(x, y - halfH * 0.5f, halfH * 0.16f, halfH * 0.28f, halfH * 0.16f, 255);
        }
        if (which == '4' || which == '5') {
            const float at = y + (which == '4' ? 0.24f : -0.10f) * halfH;
            s.Edged(x - halfW, at, halfH * 0.11f, halfH * 0.15f, halfH * 0.07f, 2.0f, Edge, 255);
            const char text[2] = { which, '\0' };
            s.Text(text, x, y + halfH * 0.42f, halfH * 0.42f, halfH * 0.4f, 255);
        }
    }

    constexpr char MouseButton(const Icon& icon) {
        return icon.m_Text[0] == '@' && icon.m_Text[1] == 'm' && icon.m_Text[2] != 'o' ? icon.m_Text[2] : '\0';
    }

    /* Een toets of muisknop zoals hij er bij deze speler uitziet ; None : er zit niets op. room : zo breed mag hij hooguit zijn (half). */
    constexpr void Input(Scene& s, const Icon& icon, float x, float y, float half, bool on, float room = 1000.0f) {
        if (icon.m_Frame == icon_draw::Frame::Mouse)
            return Mouse(s, MouseButton(icon), x, y, half * 1.12f);
        const int n = icon_draw::Length(icon.m_Text);
        const bool wide = icon.m_Text[0] == '@' ? icon_draw::Same(icon.m_Text, "@space") : n > 2;
        Key(s, icon.m_Frame == icon_draw::Frame::None ? "-" : icon.m_Text, x, y, wide ? Min(half * 1.5f, room) : half, wide ? half * 0.86f : half, on);
    }

    /* Welke knop het spel laat zien, in zijn volgorde (frames van de animatie TexPattern in PaMessageTipsDrcImageNN_00) : ZL L ZR R A B X Y
       + -, het kruis, de linkerstick en de rechterstick. */
    inline constexpr int Frames = 33;
    /* Kanten van een stick of het kruis, met on : boven 1, onder 2, links 4, rechts 8. */
    struct Move {
        char m_Stick;   /* 'L' 'R' 'D', of 0 : een losse knop */
        std::uint8_t m_On;
    };
    inline constexpr Move Moves[Frames] = { {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, { 'D', 15 }, {}, {}, {}, {}, { 'D', 3 }, { 'D', 12 },
        { 'L', 1 }, { 'L', 2 }, { 'L', 4 }, { 'L', 8 }, { 'L', 3 }, { 'L', 12 }, {}, { 'R', 1 }, { 'R', 2 }, { 'R', 4 }, { 'R', 8 }, { 'R', 3 }, { 'R', 12 }, {},
        { 'L', 15 }, { 'R', 15 } };

    /* Plek van een toets in een van de vier plaatjes, in beeldpunten. */
    struct Spot {
        float m_X, m_Y, m_Half;
    };
    /* Per frame van een losse knop ; bij een stick de hele groep (straal). Het blad is dat van het spel (tip_rules::ViewOf). */
    inline constexpr Spot LeftKeys { 114.0f, 112.0f, 62.0f }, RightKeys { 92.0f, 178.0f, 43.0f };
    inline constexpr Spot Spots[Frames] = { { 114.0f, 62.0f, 38.0f }, { 114.0f, 166.0f, 38.0f }, { 114.0f, 62.0f, 38.0f }, { 114.0f, 166.0f, 38.0f },
        { 42.0f, 42.0f, 25.0f }, { 114.0f, 42.0f, 25.0f }, { 186.0f, 42.0f, 25.0f }, { 42.0f, 112.0f, 25.0f }, { 114.0f, 112.0f, 25.0f }, { 34.0f, 36.0f, 21.0f },
        {}, { 87.0f, 206.0f, 18.0f }, { 141.0f, 206.0f, 18.0f }, { 33.0f, 206.0f, 18.0f }, { 195.0f, 206.0f, 18.0f }, {}, {},
        LeftKeys, LeftKeys, LeftKeys, LeftKeys, LeftKeys, LeftKeys, { 192.0f, 60.0f, 21.0f },
        RightKeys, RightKeys, RightKeys, RightKeys, RightKeys, RightKeys, { 190.0f, 126.0f, 24.0f }, LeftKeys, RightKeys };

    /* Toets i (boven, onder, links, rechts) van een stick, zoals WASD ligt. */
    constexpr Spot SideSpot(bool left, int i) {
        const Spot at = left ? LeftKeys : RightKeys;
        const float step = left ? 41.0f : 34.0f;
        return { at.m_X + (i == 2 ? -step : i == 3 ? step : 0.0f), at.m_Y + (i == 0 ? -0.5f : 0.5f) * step, left ? 18.0f : 15.0f };
    }

    /* De toetsen van deze speler. */
    struct Keys {
        Icon m_Buttons[12];   /* ZL L ZR R A B X Y P M, en indrukken van de linker- en rechterstick */
        Icon m_Left[4], m_Right[4], m_Cross[4];
    };
    /* Een van de vier plaatjes met toetsen. */
    constexpr void DrawKeySheet(Scene& s, const Keys& keys, int sheet) {
        s.Clear();
        const auto button = [&](int frame, int which) {
            const Spot at = Spots[frame];
            Input(s, keys.m_Buttons[which], at.m_X, at.m_Y, at.m_Half, true, at.m_Half > 30.0f ? 60.0f : at.m_Half * 1.3f);
        };
        if (sheet < 2) {
            button(2 * sheet, 2 * sheet);
            button(2 * sheet + 1, 2 * sheet + 1);
            return;
        }
        const bool left = sheet == 3;
        if (const auto& sides = left ? keys.m_Left : keys.m_Right; sides[0].m_Frame == icon_draw::Frame::Mouse)
            Mouse(s, '\0', Spots[left ? 31 : 32].m_X, Spots[left ? 31 : 32].m_Y, 31.0f);
        else
            for (int i = 0; i < 4; i++) {
                const Spot at = SideSpot(left, i);
                Input(s, sides[i], at.m_X, at.m_Y, at.m_Half, true, at.m_Half);
            }
        if (left) {
            button(9, 9);
            button(23, 10);
            for (int i = 0; i < 4; i++)
                Input(s, keys.m_Cross[i], Spots[11 + i].m_X, Spots[11 + i].m_Y, Spots[11 + i].m_Half, true, 25.0f);
        } else {
            for (int frame = 4; frame < 9; frame++)
                button(frame, frame);
            button(30, 11);
        }
    }

}
