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

}
