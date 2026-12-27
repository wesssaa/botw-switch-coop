#pragma once

/*
 * Onze eigen teksten noemen een knop als {A}, {ZL}, {P} (plus) of {LS} (de linkerstick, met lidwoord). Hier komt daarvoor in de plaats
 * hoe die knop heet op wat deze speler in handen heeft. Weten we dat niet, dan gewoon de letter van de Switch.
 * Geen spelcode : tools/test_icon_words.cpp.
 */
#include "icon_rules.hpp"

#include <cstddef>
#include <cstring>

namespace coop::icon_words {

    namespace detail {

        struct Word {
            const char* m_Text;
            const char* m_Nl;
            const char* m_En;
        };
        inline constexpr Word Symbols[] = {
            { "@shift", "Shift", "Shift" }, { "@caps", "Caps Lock", "Caps Lock" }, { "@space", "spatie", "Space" }, { "@enter", "Enter", "Enter" },
            { "@back", "Backspace", "Backspace" }, { "@tab", "Tab", "Tab" }, { "@arrows", "de pijltjes", "the arrow keys" },
            { "@up", "pijl omhoog", "Up" }, { "@down", "pijl omlaag", "Down" }, { "@left", "pijl links", "Left" }, { "@right", "pijl rechts", "Right" },
            { "@menu", "Menu", "Menu" }, { "@view", "View", "View" }, { "@share", "Share", "Share" },
            { "@cross", "kruisje", "Cross" }, { "@circle", "rondje", "Circle" }, { "@square", "vierkantje", "Square" }, { "@tri", "driehoekje", "Triangle" },
            { "@ml", "de linkermuisknop", "left click" }, { "@mr", "de rechtermuisknop", "right click" }, { "@mm", "het muiswiel", "wheel click" },
            { "@m4", "muisknop 4", "mouse 4" }, { "@m5", "muisknop 5", "mouse 5" }, { "@mouse", "de muis", "the mouse" },
            { "CTRL", "Ctrl", "Ctrl" }, { "ALT", "Alt", "Alt" }, { "ESC", "Esc", "Esc" }, { "MENU", "Menu", "Menu" },
        };

        inline const char* Spell(const char* text, bool english) {
            for (const auto& w : Symbols)
                if (std::strcmp(w.m_Text, text) == 0)
                    return english ? w.m_En : w.m_Nl;
            return text;
        }

    }

    /* Hoe heet deze knop ? */
    inline const char* NameOf(int slot, const icon_rules::Set& set, bool english) {
        if (const auto& icon = set.m_Icons[slot]; set.m_Known && icon.m_Frame != icon_rules::Frame::None)
            return detail::Spell(icon.m_Text, english);
        const char* name = icon_rules::Names[slot].m_Name;
        return std::strcmp(name, "P") == 0 ? "+" : std::strcmp(name, "M") == 0 ? "-"
            : std::strcmp(name, "LS") == 0 ? (english ? "the left stick" : "de linkerstick")
            : std::strcmp(name, "RS") == 0 ? (english ? "the right stick" : "de rechterstick") : name;
    }

    /* Vult de namen in ; wat geen knop is, blijft staan. Vooraan een zin komt er een hoofdletter. Geeft false als er niets te vullen was. */
    inline bool Fill(const char* in, const icon_rules::Set& set, bool english, char* out, std::size_t cap) {
        std::size_t n = 0;
        bool filled = false;
        while (*in != '\0' && n + 1 < cap) {
            const char* shut = *in == '{' ? std::strchr(in, '}') : nullptr;
            const int slot = shut != nullptr && shut - in <= 5 ? icon_rules::Find(in + 1, static_cast<int>(shut - in) - 1) : -1;
            if (slot < 0) {
                out[n++] = *in++;
                continue;
            }
            const bool first = n == 0 || out[n - 1] == '\f' || (n > 1 && (out[n - 1] == ' ' || out[n - 1] == '\n') && out[n - 2] == '.');
            const char* name = NameOf(slot, set, english);
            for (int i = 0; name[i] != '\0' && n + 1 < cap; i++)
                out[n++] = first && i == 0 && name[0] >= 'a' && name[0] <= 'z' ? static_cast<char>(name[0] - 'a' + 'A') : name[i];
            in = shut + 1;
            filled = true;
        }
        out[n] = '\0';
        return filled;
    }

    /* Hetzelfde voor een tekst met bladzijden ('\f') van een paar regels. Past een bladzijde niet meer, dan worden de regels opnieuw
       verdeeld, zo nodig over een bladzijde meer. */
    inline void FillPages(const char* in, const icon_rules::Set& set, bool english, int lineChars, int pageLines, char* out, std::size_t cap) {
        std::size_t n = 0;
        const auto put = [&](char c) { if (n + 1 < cap) out[n++] = c; };
        while (true) {
            const char* end = std::strchr(in, '\f');
            const std::size_t length = end != nullptr ? static_cast<std::size_t>(end - in) : std::strlen(in);
            char page[256], full[384];
            const std::size_t size = length < sizeof(page) - 1 ? length : sizeof(page) - 1;
            std::memcpy(page, in, size);
            page[size] = '\0';
            Fill(page, set, english, full, sizeof(full));
            bool fits = true;
            int chars = 0;
            for (const char* p = full; *p != '\0'; p++) {
                chars = *p == '\n' ? 0 : chars + ((static_cast<unsigned char>(*p) & 0xc0) != 0x80);
                fits &= chars <= lineChars;
            }
            if (fits)
                for (const char* p = full; *p != '\0'; p++)
                    put(*p);
            else {
                int line = 0, lines = 1;
                for (const char* p = full; *p != '\0';) {
                    const char* word = p;
                    int letters = 0;
                    for (; *p != '\0' && *p != ' ' && *p != '\n'; p++)
                        letters += (static_cast<unsigned char>(*p) & 0xc0) != 0x80;
                    if (line > 0 && line + 1 + letters > lineChars) {
                        put(lines == pageLines ? '\f' : '\n');
                        lines = lines == pageLines ? 1 : lines + 1;
                        line = 0;
                    } else if (line > 0) {
                        put(' ');
                        line++;
                    }
                    line += letters;
                    for (; word < p; word++)
                        put(*word);
                    while (*p == ' ' || *p == '\n')
                        p++;
                }
            }
            if (end == nullptr)
                break;
            put('\f');
            in = end + 1;
        }
        out[n] = '\0';
    }

}
