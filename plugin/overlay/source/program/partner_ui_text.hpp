#pragma once

/*
 * Teksten van de partner in het spel (partner_ui.cpp), zonder spelcode : los te testen
 * (tools/test_partner_ui_text.cpp). Zelfde weergave als het partnerpaneel van de launcher
 * (tools/launcher/PartnerHud.cs : Hearts, Directions).
 */
namespace coop::partner_ui_text {

    /* Windrichting 0..7 (N, NO, O, ZO, Z, ZW, W, NW) uit een koers in graden (0 = noord, met de klok mee),
       -1 als de koers onbekend is. Zelfde afronding als PartnerHud.cs : (graden + 22) / 45 % 8. */
    constexpr int DirectionIndex(int degrees) {
        return degrees < 0 ? -1 : ((degrees % 360) + 22) / 45 % 8;
    }

    constexpr const char* DirectionName(int index, bool english) {
        constexpr const char* Nl[8] = { "N", "NO", "O", "ZO", "Z", "ZW", "W", "NW" };
        constexpr const char* En[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
        return index < 0 || index > 7 ? "" : english ? En[index] : Nl[index];
    }

    /*
     * Harten uit kwarten, in UTF-16 voor een tekstvak van het spel : 31 -> "7¾", 84 -> "21", 1 -> "¼",
     * 0 -> "0". De tekens ¼ ½ ¾ (U+00BC..U+00BE) staan in het lettertype NormalS_00 van het spel
     * (Font/Font_EU.sbfarc, CMAP gecontroleerd op 2026-12-20). Geeft het aantal tekens terug (zonder 0).
     */
    constexpr int Hearts(int quarters, char16_t* out, int cap) {
        if (cap < 1)
            return 0;
        if (quarters < 0)
            quarters = 0;
        const int whole = quarters / 4, rest = quarters % 4;
        char16_t digits[12] = {};
        int n = 0;
        if (whole > 0 || rest == 0) {
            int v = whole;
            do {
                digits[n++] = static_cast<char16_t>(u'0' + v % 10);
                v /= 10;
            } while (v > 0 && n < 11);
        }
        int len = 0;
        while (n > 0 && len + 1 < cap)
            out[len++] = digits[--n];
        if (rest != 0 && len + 1 < cap)
            out[len++] = static_cast<char16_t>(0x00BC + rest - 1);
        out[len] = 0;
        return len;
    }

    /* Afstand en richting onder de minimap : "120 m NO", "1,4 km ZW" (Engels "1.4 km SW"), zonder richting "3 m".
       Schrijft UTF-8 (ASCII) in out ; geeft de lengte terug. */
    constexpr int Distance(int meters, int direction, bool english, char* out, int cap) {
        if (cap < 1)
            return 0;
        int len = 0;
        auto put = [&](char c) {
            if (len + 1 < cap)
                out[len++] = c;
        };
        auto number = [&](int v) {
            char d[12] = {};
            int n = 0;
            do {
                d[n++] = static_cast<char>('0' + v % 10);
                v /= 10;
            } while (v > 0 && n < 11);
            while (n > 0)
                put(d[--n]);
        };
        if (meters < 0)
            meters = 0;
        if (meters < 1000) {
            number(meters);
            put(' ');
            put('m');
        } else {
            const int tenths = (meters + 50) / 100;  /* 1450 m -> 15 -> "1,5 km" */
            number(tenths / 10);
            if (tenths < 1000) {
                put(english ? '.' : ',');
                put(static_cast<char>('0' + tenths % 10));
            }
            put(' ');
            put('k');
            put('m');
        }
        const char* dir = DirectionName(direction, english);
        if (*dir != '\0') {
            put(' ');
            for (; *dir != '\0'; ++dir)
                put(*dir);
        }
        out[len] = '\0';
        return len;
    }

    /* Aftelklok van het redden : "Redden: 1:32" (wij kunnen nog niet redden) of "Redt jou: 0:45" (de partner kan ons nog
       niet redden) ; leeg als er niets loopt. Past in het tekstvak onder de minimap (23 tekens). */
    constexpr int RescueClock(int seconds, bool own, bool english, char* out, int cap) {
        if (cap < 1)
            return 0;
        int len = 0;
        auto put = [&](char c) {
            if (len + 1 < cap)
                out[len++] = c;
        };
        if (seconds > 0) {
            if (seconds > 5999)
                seconds = 5999;
            for (const char* p = own ? (english ? "Rescue: " : "Redden: ") : (english ? "Saves you: " : "Redt jou: "); *p != '\0'; ++p)
                put(*p);
            const int minutes = seconds / 60, rest = seconds % 60;
            if (minutes >= 10)
                put(static_cast<char>('0' + minutes / 10));
            put(static_cast<char>('0' + minutes % 10));
            put(':');
            put(static_cast<char>('0' + rest / 10));
            put(static_cast<char>('0' + rest % 10));
        }
        out[len] = '\0';
        return len;
    }

    /* ---- Naam boven het hoofd ---- */

    constexpr int NameChars = 16; /* het "…" telt mee */

    /* Volgend teken uit UTF-8 ; kapotte of afgebroken tekens geven 0xfffd. Leest nooit voorbij de afsluitende 0. */
    constexpr char32_t NextChar(const char*& p) {
        const auto lead = static_cast<unsigned char>(*p++);
        if (lead < 0x80)
            return lead;
        const int more = lead >= 0xF0 && lead < 0xF5 ? 3 : lead >= 0xE0 && lead < 0xF0 ? 2 : lead >= 0xC2 && lead < 0xE0 ? 1 : 0;
        if (more == 0)
            return 0xFFFD;
        char32_t c = lead & (0x3F >> more);
        for (int i = 0; i < more; i++) {
            if ((static_cast<unsigned char>(*p) & 0xC0) != 0x80)
                return 0xFFFD;
            c = c << 6 | (static_cast<unsigned char>(*p++) & 0x3F);
        }
        return c;
    }

    /*
     * Leesbare letters voor een teken : zelf als het spel het in zijn Europese talen gebruikt, anders zonder accent (Å -> A,
     * ł -> l) of in gewone letters (Ж -> Zh). nullptr : weglaten (emoji, tekens die het lettertype niet zeker heeft).
     */
    constexpr const char16_t* Readable(char32_t c, char16_t (&one)[2]) {
        constexpr const char16_t* Same = u"ÀÁÂÄÇÈÉÊËÌÍÎÏÑÒÓÔÖÙÚÛÜßàáâäçèéêëìíîïñòóôöùúûüŒœ°…";
        constexpr const char16_t* Latin1From = u"ÃÅÆÐÕØÝÞãåæðõøýþÿ";
        constexpr const char16_t* Latin1To[] = { u"A", u"A", u"AE", u"D", u"O", u"O", u"Y", u"Th", u"a", u"a", u"ae", u"d", u"o", u"o",
                                                 u"y", u"th", u"y" };
        /* U+0100..U+017F zonder accent, en U+0430..U+044F (Russisch, kleine letters). */
        constexpr const char16_t* ExtendedA = u"AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLl"
                                              u"LlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
        constexpr const char16_t* Russian[] = { u"a", u"b", u"v", u"g", u"d", u"e", u"zh", u"z", u"i", u"y", u"k", u"l", u"m", u"n", u"o",
                                                u"p", u"r", u"s", u"t", u"u", u"f", u"kh", u"ts", u"ch", u"sh", u"shch", u"", u"y", u"",
                                                u"e", u"yu", u"ya" };
        constexpr const char16_t* RussianCapital[] = { u"A", u"B", u"V", u"G", u"D", u"E", u"Zh", u"Z", u"I", u"Y", u"K", u"L", u"M", u"N",
                                                       u"O", u"P", u"R", u"S", u"T", u"U", u"F", u"Kh", u"Ts", u"Ch", u"Sh", u"Shch", u"",
                                                       u"Y", u"", u"E", u"Yu", u"Ya" };
        if (c >= 0xFF01 && c <= 0xFF5E) /* brede letters */
            c -= 0xFEE0;
        if (c == 0xA0 || c == 0x3000)
            c = ' ';
        if (c == 0x2018 || c == 0x2019)
            c = '\'';
        if (c == 0x201C || c == 0x201D)
            c = '"';
        if (c >= 0x2010 && c <= 0x2015)
            c = '-';
        bool same = c >= 0x20 && c < 0x7F;
        for (const char16_t* p = Same; *p != 0 && !same; ++p)
            same = *p == c;
        if (same) {
            one[0] = static_cast<char16_t>(c);
            one[1] = 0;
            return one;
        }
        for (int i = 0; Latin1From[i] != 0; i++)
            if (Latin1From[i] == c)
                return Latin1To[i];
        if (c >= 0x100 && c <= 0x17F) {
            one[0] = ExtendedA[c - 0x100];
            one[1] = 0;
            return one;
        }
        if (c >= 0x410 && c <= 0x42F)
            return RussianCapital[c - 0x410];
        if (c >= 0x430 && c <= 0x44F)
            return Russian[c - 0x430];
        return c == 0x401 ? u"Yo" : c == 0x451 ? u"yo" : nullptr;
    }

    /* Naam van UTF-8 naar tekens die het spel kan tonen, zonder dubbele spaties, hoogstens NameChars lang (dan met "…").
       Geeft de lengte terug, of 0 als er geen letter of cijfer overblijft : dan hoort er "Speler N" te staan. */
    constexpr int PartnerName(const char* utf8, char16_t (&out)[NameChars + 1]) {
        int len = 0;
        bool space = false, letter = false, cut = false;
        while (*utf8 != '\0' && !cut) {
            char16_t one[2] = {};
            const char16_t* text = Readable(NextChar(utf8), one);
            for (; text != nullptr && *text != 0 && !cut; ++text) {
                if (*text == u' ') {
                    space = len > 0;
                    continue;
                }
                if (len + (space ? 2 : 1) > NameChars) {
                    cut = true;
                    break;
                }
                if (space)
                    out[len++] = u' ';
                space = false;
                out[len++] = *text;
                letter |= (*text >= u'0' && *text <= u'9') || (*text >= u'A' && *text <= u'Z') || (*text >= u'a' && *text <= u'z')
                    || (*text >= 0xC0 && *text != 0x2026);
            }
        }
        if (cut) {
            if (len == NameChars)
                len--;
            if (out[len - 1] == u' ')
                len--;
            out[len++] = 0x2026;
        }
        out[letter ? len : 0] = 0;
        return letter ? len : 0;
    }

    /* ---- Spelerslijst onderin ---- */

    constexpr int ListChars = 4 + NameChars;

    /* Ruwe breedte van een letter, in tienden van een gewone kleine letter. */
    constexpr int Width(char16_t c) {
        for (const char16_t* p = u"iljtfrI.,:;'|!()[] "; *p != 0; ++p)
            if (*p == c)
                return 6;
        for (const char16_t* p = u"mwMW@\u0152\u0153"; *p != 0; ++p)
            if (*p == c)
                return 16;
        return c >= u'A' && c <= u'Z' ? 13 : 10;
    }

    /* "P2: naam" ; de naam wordt met "\u2026" afgekapt voor hij in de volgende kolom komt. */
    constexpr void ListName(const char* utf8, int number, bool english, char16_t (&out)[ListChars + 1]) {
        constexpr int Room = 100;
        char16_t name[NameChars + 1] = {};
        int len = PartnerName(utf8, name), width = 0;
        if (len == 0) {
            for (const char16_t* p = english ? u"Player " : u"Speler "; *p != 0; ++p)
                name[len++] = *p;
            name[len++] = static_cast<char16_t>(u'0' + number % 10);
        }
        for (int i = 0; i < len; i++)
            width += Width(name[i]);
        if (width > Room) {
            while (len > 1 && width > Room - 10)
                width -= Width(name[--len]);
            while (len > 1 && name[len - 1] == u' ')
                len--;
            name[len++] = u'\u2026';
        }
        int at = 0;
        out[at++] = u'P';
        out[at++] = static_cast<char16_t>(u'0' + number % 10);
        out[at++] = u':';
        out[at++] = u' ';
        for (int i = 0; i < len; i++)
            out[at++] = name[i];
        while (at <= ListChars)
            out[at++] = 0;
    }

}
