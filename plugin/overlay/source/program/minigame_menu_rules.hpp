#pragma once

#include <cstdint>

/* Knop Minigames (minigame_menu.cpp), het deel zonder spelcode : los te testen (tools/test_minigame_menu.cpp). */
namespace coop::minigame_menu_rules {

    constexpr int Empty = -1, More = -2, Leave = -3;   /* regel van de lijst : leeg, "Meer" of "Terug" */

    /* De lijst vult de regels van boven naar beneden en sluit af met "Terug". Past niet alles op een bladzijde, dan staat daar "Meer" boven. */
    constexpr int PerPage(int rows, int count) { return count <= rows - 1 ? rows - 1 : rows - 2; }
    constexpr int Pages(int rows, int count) {
        const int per = PerPage(rows, count);
        return per < 1 || count < 1 ? 1 : (count + per - 1) / per;
    }
    /* De regel van "Terug" ; nooit boven "least", de knop waar de cursor bij het openen op staat. */
    constexpr int LeaveRow(int rows, int count, int least) { return count > rows - 1 ? rows - 1 : count > least ? count : least; }
    /* Welke minigame op deze regel staat. De laatste bladzijde is altijd vol (met een paar van de vorige), dus nergens een gat. */
    constexpr int GameAt(int rows, int count, int page, int row, int least) {
        if (row < 0 || row >= rows)
            return Empty;
        if (row == LeaveRow(rows, count, least))
            return Leave;
        if (count <= rows - 1)
            return row < count ? row : Empty;
        const int per = PerPage(rows, count), first = page * per;
        return row == per ? More : (first < count - per ? first : count - per) + row;
    }
    /* "Alleen", "Samen" en "Terug" staan onder elkaar vanaf de gekozen regel, en nooit lager dan "Terug" in de lijst : dan staat de
       cursor er al op, en na terug nooit op een lege regel. */
    constexpr int AloneRow(int chosen, int leave) { return chosen <= leave - 2 ? chosen : leave - 2; }

    /* De naam van het gekozen spel gebruikt een knop die bij de keuze over is, nooit een van de drie regels zelf (vanaf vier regels). */
    constexpr int TitleRow(int rows, int alone) { return alone + 2 < rows - 1 ? rows - 1 : 0; }

    /* Zoveel smaller moet een tekst om te passen. Geschat, liever iets te breed : "Klimrace" is op de knop 81 breed (foto, 26-12). */
    constexpr float Fit(const char16_t* text, int length, float width) {
        float wide = 0.0f;
        for (int i = 0; i < length; i++) {
            const char16_t c = text[i];
            const bool thin = c == u' ' || c == u'i' || c == u'j' || c == u'l' || c == u'.' || c == u',' || c == u':' || c == u'\'' || c == u'1';
            const bool fat = c == u'm' || c == u'w' || c == u'M' || c == u'W';
            wide += thin ? 6.5f : fat ? 16.5f : c >= u'A' && c <= u'Z' ? 13.5f : 11.0f;
        }
        return wide <= width ? 1.0f : width / wide > 0.6f ? width / wide : 0.6f;
    }

    enum class Block : int { None, HostAway, Dungeon, Event, Fight };

    /* Waarom er nu geen minigame kan beginnen. */
    constexpr Block WhyBlocked(bool hostAway, bool mainField, bool event, bool fight) {
        return hostAway ? Block::HostAway : !mainField ? Block::Dungeon : event ? Block::Event : fight ? Block::Fight : Block::None;
    }

    /* 62340 -> "1:02,3" (Engels "1:02.3"). Geeft de lengte terug. */
    constexpr int Time(std::uint32_t ms, bool english, char* out, int cap) {
        const std::uint32_t tenths = ms / 100, minutes = tenths / 600, seconds = tenths / 10 % 60;
        char digits[10] = {};
        int n = 0, len = 0;
        for (std::uint32_t v = minutes; n == 0 || v != 0; v /= 10)
            digits[n++] = static_cast<char>('0' + v % 10);
        const auto put = [&](char c) {
            if (len + 1 < cap)
                out[len++] = c;
        };
        while (n > 0)
            put(digits[--n]);
        put(':');
        put(static_cast<char>('0' + seconds / 10));
        put(static_cast<char>('0' + seconds % 10));
        put(english ? '.' : ',');
        put(static_cast<char>('0' + tenths % 10));
        if (cap > 0)
            out[len] = '\0';
        return len;
    }

    /* UTF-8 -> UTF-16 (alleen het basisvlak : namen en vaste tekst). Geeft het aantal tekens terug. */
    constexpr int ToUtf16(const char* in, char16_t* out, int cap) {
        int n = 0;
        while (*in != '\0' && n < cap - 1) {
            const auto c = static_cast<unsigned char>(*in++);
            const int more = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : 3;
            std::uint32_t code = more == 0 ? c : c & (0x3fu >> more);
            for (int i = 0; i < more && (static_cast<unsigned char>(*in) & 0xc0) == 0x80; i++)
                code = code << 6 | (static_cast<unsigned char>(*in++) & 0x3fu);
            out[n++] = code < 0x10000 ? static_cast<char16_t>(code) : u'?';
        }
        out[n] = u'\0';
        return n;
    }

    /* Na "Alleen spelen" moet het menu dicht : B, 120 ms lang, vanaf "from". Eens per ClosePeriodMs opnieuw zolang de bladzijde nog loopt
       (page : tijd van haar laatste beeld), hooguit CloseLimitMs. */
    constexpr std::uint64_t ClosePeriodMs = 600, CloseLimitMs = 8000, PageGoneMs = 200;
    constexpr bool CloseDone(std::uint64_t now, std::uint64_t from, std::uint64_t page) {
        return now >= from + CloseLimitMs || (now >= from && now >= page + PageGoneMs);
    }
    constexpr bool ClosePress(std::uint64_t now, std::uint64_t from, std::uint64_t page) {
        return now >= from && !CloseDone(now, from, page) && (now - from) % ClosePeriodMs < 120;
    }

}
