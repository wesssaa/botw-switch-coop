#pragma once

#include <cstddef>

namespace coop {

    /* Aantal tekens in UTF-8-tekst. */
    constexpr int TextLength(const char* text) {
        int n = 0;
        for (; *text != '\0'; text++)
            n += (static_cast<unsigned char>(*text) & 0xc0) != 0x80;
        return n;
    }

    /* Hooguit max tekens (UTF-8). Te lang : "…" aan het einde, nooit midden in een teken. in == out mag. */
    constexpr void ClipText(char* out, std::size_t cap, const char* in, int max) {
        constexpr char Dots[] = "…";
        if (cap == 0)
            return;
        std::size_t n = 0, end = 0;   /* end : tot hier past "…" er nog achter */
        int chars = 0;
        while (in[n] != '\0' && chars < max) {
            std::size_t next = n + 1;
            while ((static_cast<unsigned char>(in[next]) & 0xc0) == 0x80)
                next++;
            if (next >= cap)
                break;
            if (n + sizeof(Dots) <= cap)
                end = n;
            for (; n < next; n++)
                out[n] = in[n];
            chars++;
        }
        if (in[n] != '\0' && cap >= sizeof(Dots) && max > 0) {
            while (end > 0 && out[end - 1] == ' ')
                end--;
            for (n = 0; n < sizeof(Dots) - 1; n++)
                out[end + n] = Dots[n];
            n += end;
        }
        out[n] = '\0';
    }

}
