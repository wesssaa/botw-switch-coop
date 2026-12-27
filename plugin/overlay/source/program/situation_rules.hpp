#pragma once

#include <cstdint>

/*
 * Eigen toetsen per situatie (motor, paard, Magnesis), zonder spelcode (tools/test_situation_rules.cpp).
 *
 * De mod zegt welke situatie het is (« B n », over de verbinding van de muis), de launcher weet welke toets daar wat doet. Hij stuurt dan niet
 * alleen de muisknoppen en tweede toetsen, maar alles wat er volgens die indeling ingedrukt is, met het nummer van de situatie erbij. De mod
 * neemt dat in plaats van wat Ryujinx van het toetsenbord doorgeeft. Kloppen de twee nummers niet (net gewisseld, een oudere launcher, geen
 * verbinding meer), dan gelden de gewone toetsen van Ryujinx.
 *
 * Er kan niets blijven hangen : elke lezing is alles wat er dan ingedrukt is. Een toets die bij het wisselen nog vast is en daardoor ineens een
 * andere knop zou geven, telt pas weer als hij los is geweest. Anders was sneller rijden bij het openen van het menu meteen « terug ».
 */
namespace coop::situation {

    /* De nummers zijn een afspraak met de launcher : alleen achteraan erbij. */
    enum class Kind : std::uint8_t { Normal, Motor, Horse, Magnesis, Count };
    inline constexpr int Kinds = static_cast<int>(Kind::Count);
    inline constexpr const char* Names[Kinds] = { "gewone toetsen", "motor", "paard", "Magnesis" };

    constexpr std::uint64_t Buttons = 0xffff, StickL = 0xfull << 16, StickR = 0xfull << 20;   /* links, omhoog, rechts, omlaag */
    constexpr int Full = 32767, Slant = 23170;   /* zo geeft Ryujinx een toets op de stick, recht en schuin (genormaliseerd) */

    struct Pad {
        std::uint64_t m_Buttons = 0;
        int m_LX = 0, m_LY = 0, m_RX = 0, m_RY = 0;   /* omhoog is positief */
        constexpr bool operator==(const Pad&) const = default;
    };

    /* Staat de stick zoals toetsen hem zetten ? Een echte stick blijft van de speler. */
    constexpr bool FromKeys(int x, int y) {
        const auto near = [](int v, int to) { return (v < 0 ? -v : v) >= to - 200 && (v < 0 ? -v : v) <= to + 200; };
        return (x == 0 && y == 0) || (x == 0 && near(y, Full)) || (y == 0 && near(x, Full)) || (near(x, Slant) && near(y, Slant));
    }

    /* Wat het toetsenbord volgens Ryujinx geeft, eruit ; de richtingen van de launcher (acht bits, eerst de linkerstick) erin. De knoppen
       komen er daarna bij, samen met die van de muis. */
    constexpr Pad Instead(Pad pad, std::uint32_t sticks) {
        if (!FromKeys(pad.m_LX, pad.m_LY) || !FromKeys(pad.m_RX, pad.m_RY))
            return pad;
        const auto stick = [](std::uint32_t way, int& x, int& y) {
            const int right = ((way & 4) != 0) - ((way & 1) != 0), up = ((way & 2) != 0) - ((way & 8) != 0), far = right != 0 && up != 0 ? Slant : Full;
            x = right * far;
            y = up * far;
            return static_cast<std::uint64_t>((right < 0 ? 1 : 0) | (up > 0 ? 2 : 0) | (right > 0 ? 4 : 0) | (up < 0 ? 8 : 0));
        };
        pad.m_Buttons &= ~(Buttons | StickL | StickR);
        pad.m_Buttons |= stick(sticks & 0xf, pad.m_LX, pad.m_LY) << 16;
        pad.m_Buttons |= stick(sticks >> 4 & 0xf, pad.m_RX, pad.m_RY) << 20;
        return pad;
    }

    /* Welke indeling er nu echt geldt, en welke knoppen eerst los moeten. */
    class Layout {
    public:
        /* Een keer per beeld. keys : de knoppen van het spel (de onderste zestien bits) volgens die indeling. */
        constexpr void Step(Kind kind, std::uint64_t keys) {
            keys &= Buttons;
            m_Dead = kind != m_Kind ? keys & ~m_Last & ~Soft(kind) : m_Dead & keys;
            m_Kind = kind;
            m_Last = keys & ~m_Dead;
        }
        constexpr Kind Now() const { return m_Kind; }
        constexpr std::uint64_t Dead() const { return m_Dead; }

    private:
        /* Gas en remmen mogen meteen : wie met W vast weer uit het menu komt, rijdt door. */
        static constexpr std::uint64_t Soft(Kind kind) { return kind == Kind::Motor ? 3u : 0u; }

        Kind m_Kind = Kind::Normal;
        std::uint64_t m_Dead = 0, m_Last = 0;
    };

    /* Het muiswiel terwijl Link iets met Magnesis vasthoudt : omhoog is verder weg (kruis omhoog), omlaag dichterbij. Het spel kent alleen
       vasthouden, dus een tik is even vasthouden en meer tikken is langer. */
    class Reach {
    public:
        static constexpr std::uint64_t Up = 1u << 13, Down = 1u << 15, TickMs = 130;
        static constexpr int Most = 8;

        /* wheel : tikken, omlaag is positief. */
        constexpr std::uint64_t Step(std::uint64_t now, int wheel) {
            if (wheel != 0) {
                const bool down = wheel > 0;
                if (down != m_Down || m_Until < now)
                    m_Until = now;
                m_Down = down;
                m_Until += TickMs * static_cast<std::uint64_t>(down ? wheel : -wheel);
                if (m_Until > now + TickMs * Most)
                    m_Until = now + TickMs * Most;
            }
            return now < m_Until ? (m_Down ? Down : Up) : 0;
        }
        constexpr void Reset() { m_Until = 0; }

    private:
        std::uint64_t m_Until = 0;
        bool m_Down = false;
    };

    /* Naar de launcher, alleen bij verandering en alleen als hij er zelf om vroeg (Situations in regel M) : een oudere leest zijn kant nooit leeg.
       -1 : niets te melden. */
    class Tell {
    public:
        constexpr void Fresh() { m_Told = -1; }
        constexpr int Step(bool asked, Kind kind) {
            if (!asked || m_Told == static_cast<int>(kind))
                return -1;
            return m_Told = static_cast<int>(kind);
        }

    private:
        int m_Told = -1;
    };

}
