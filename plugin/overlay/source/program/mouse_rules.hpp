#pragma once

#include <cstdint>

/*
 * Toetsenbord en muis, zonder spelcode : los te testen (tools/test_mouse_rules.cpp). De launcher leest de muis en stuurt tellers
 * (mouse_input.cpp) ; hier wordt daar de rechterstick en het pijltjeskruis van gemaakt. Alleen voor deze speler, er gaat niets
 * naar de partner.
 *
 * Camera : de muis geeft graden (Turn) en die gaan er bij de camera's van het spel in een keer bij (mouse_input.cpp, OnCameraStick).
 * Camera's die daar niet bij zitten krijgen de stick hieronder : het spel kent alleen een stick (een snelheid), een muis geeft een afstand. De afstand die nog gedraaid moet worden is
 * de achterstand ; elke stap duwt de stick zo ver dat die in korte tijd op is. Boven de volle uitslag kan het niet sneller : wat
 * dan te veel overblijft vervalt, anders draait de camera nog door als de muis al stilligt.
 *
 * Keuzebalk (wapens, schilden, runes, bogen, pijlen) : het kruis ingedrukt houden, de rechterstick kort opzij is een plek verder.
 */
namespace coop::mouse {

    constexpr std::uint64_t ButtonZR = 1u << 9, CrossLeft = 1u << 12, CrossUp = 1u << 13, CrossRight = 1u << 14;
    constexpr std::uint64_t CrossBars = CrossLeft | CrossUp | CrossRight;
    /* Van de launcher, geen knoppen van het spel (daar zijn dit richtingen van een stick) : nooit doorgeven. */
    constexpr std::uint32_t BowKey = 0x10000, WhistleKey = 0x20000;
    /* De muisknoppen zelf, naast de knop van het spel die erbij hoort (mouse_menu_rules.hpp) : links, rechts, midden, zijknop terug en vooruit. */
    constexpr std::uint32_t MouseLeft = 0x40000, MouseRight = MouseLeft << 1, MouseMiddle = MouseLeft << 2, MouseBack = MouseLeft << 3,
        MouseForward = MouseLeft << 4, MouseKeys = MouseLeft * 0x1f;
    /* De launcher kent de indelingen per situatie (situation_rules.hpp) : staat er altijd in, ook als de muis los is. */
    constexpr std::uint32_t Situations = 0x800000;
    constexpr std::uint64_t StickRLeft = 1u << 20, StickRUp = 1u << 21, StickRRight = 1u << 22, StickRDown = 1u << 23;

    struct Tuning {
        int m_Speed = 100;    /* procent */
        int m_Aim = 65;       /* procent van de snelheid met de boog gericht */
        int m_Dead = 20;      /* procent van de stick waaronder het spel niets doet */
        int m_TailMs = 180;   /* hooguit zo lang draait de camera na op volle snelheid */
        bool m_Invert = false;
        constexpr bool operator==(const Tuning&) const = default;
    };

    constexpr float Abs(float v) { return v < 0.0f ? -v : v; }
    constexpr float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

    constexpr float Length(float x, float y) {
        const float v = x * x + y * y;
        if (v <= 0.0f)
            return 0.0f;
        float r = Abs(x) > Abs(y) ? Abs(x) : Abs(y);
        for (int i = 0; i < 6; i++)
            r = 0.5f * (r + v / r);
        return r;
    }

    class Camera {
    public:
        /* Zoveel muistellen is een seconde lang de volle uitslag, bij snelheid 100. */
        static constexpr float CountsPerSecond = 4000.0f;
        static constexpr float FollowMs = 35.0f;   /* zo snel wordt de achterstand ingelopen */

        constexpr void Reset() { m_X = m_Y = 0.0f; }

        /* dx, dy : muistellen sinds de vorige stap (y omlaag). x, y : de stick van -1 tot 1 (y omhoog). */
        constexpr void Step(int dx, int dy, float dtMs, bool aim, const Tuning& t, float& x, float& y) {
            const float scale = 1000.0f / CountsPerSecond * static_cast<float>(t.m_Speed) / 100.0f
                * (aim ? static_cast<float>(t.m_Aim) / 100.0f : 1.0f);
            m_X += static_cast<float>(dx) * scale;   /* in ms op volle uitslag */
            m_Y += static_cast<float>(t.m_Invert ? dy : -dy) * scale;
            x = y = 0.0f;
            const float left = Length(m_X, m_Y);
            if (left < 0.02f || dtMs <= 0.0f) {
                if (left < 0.02f)
                    Reset();
                return;
            }
            dtMs = Clamp(dtMs, 1.0f, 100.0f);
            /* Nooit verder dan wat er over is : bij een lang beeld zou de camera anders doorschieten en terugveren. */
            const float follow = FollowMs > dtMs ? FollowMs : dtMs;
            const float speed = Clamp(left / follow, 0.0f, 1.0f);
            const float dead = static_cast<float>(t.m_Dead) / 100.0f;
            const float tilt = dead + (1.0f - dead) * speed;
            x = m_X / left * tilt;
            y = m_Y / left * tilt;
            float rest = left - speed * dtMs;
            if (rest > static_cast<float>(t.m_TailMs))
                rest = static_cast<float>(t.m_TailMs);
            m_X *= rest / left;
            m_Y *= rest / left;
        }

    private:
        float m_X = 0.0f, m_Y = 0.0f;
    };

    /* Hoeveel de camera draait, in graden : links/rechts en omhoog. Niets hiervan hangt van de tijd of het aantal beelden af. */
    struct Turn { float m_Right = 0.0f, m_Up = 0.0f; };
    constexpr float DegreesPerCount = 0.05f;   /* bij snelheid 100 : 1500 muistellen (5 cm bij 800 dpi) is 75 graden */

    constexpr Turn TurnOf(int dx, int dy, bool aim, const Tuning& t) {
        const float scale = DegreesPerCount * static_cast<float>(t.m_Speed) / 100.0f * (aim ? static_cast<float>(t.m_Aim) / 100.0f : 1.0f);
        return { static_cast<float>(dx) * scale, static_cast<float>(t.m_Invert ? dy : -dy) * scale };
    }

    /*
     * Terug van graden naar de stick : het spel rekent stick x gevoeligheid x schaal x beeldduur. Door hetzelfde te delen komt er
     * precies de gevraagde hoek uit, ook als de "stick" dan ver boven de 1 zit. De grenzen en de muren doet het spel daarna zelf.
     */
    constexpr float MostPerFrame = 120.0f;     /* graden : een halve slag of meer in een beeld zou de andere kant op gaan */
    constexpr float HoldStick = 0.001f;        /* te klein om te draaien, maar het spel kantelt dan niet zelf terug */
    constexpr float SquareDivisor = 148.0f;    /* op en neer van de volgcamera : stick in het kwadraat / 148 */

    /* speed : gevoeligheid x schaal x beeldduur. */
    constexpr float LinearStick(float degrees, float speed) {
        return speed > 0.0001f ? Clamp(degrees, -MostPerFrame, MostPerFrame) / speed : 0.0f;
    }
    /* rate : de verandering die het spel op zijn eigen schaal (0 tot 1) moet maken ; meer is omlaag kijken, de stick omhoog is min. */
    inline float SquareStick(float rate, float speed) {
        if (!(speed > 0.0001f) || rate == 0.0f)
            return 0.0f;
        const float y = __builtin_sqrtf(Abs(rate) * SquareDivisor / speed);
        return rate > 0.0f ? -y : y;
    }
    /* De hoek op en neer na deze beweging, binnen de grenzen van het spel (lo >= hi : geen grenzen). */
    constexpr float TiltAfter(float tilt, float up, float lo, float hi) {
        const float to = tilt - Clamp(up, -MostPerFrame, MostPerFrame);
        return lo < hi ? Clamp(to, lo, hi) : to;
    }

    /*
     * Kantelpuzzels (de proeven met de bewegingssensor) : een toetsenbord heeft geen sensor, dus zet de muis de stand van het blad.
     * Opzij is opzij kantelen, naar voren is de verre kant omlaag, het wiel draait het blad plat rond. Alles gezien vanaf de camera
     * en geteld vanaf het vastpakken, in graden.
     */
    struct Lean { float m_Right = 0.0f, m_Forward = 0.0f, m_Spin = 0.0f; };
    constexpr float MostLean = 170.0f;         /* verder zou het spel de andere kant op draaien */
    constexpr float SpinPerNotch = 10.0f;

    /* Drie bij drie, per rij. */
    struct Matrix { float m[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }; };
    constexpr Matrix Times(const Matrix& a, const Matrix& b) {
        Matrix r;
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++)
                r.m[i * 3 + j] = a.m[i * 3] * b.m[j] + a.m[i * 3 + 1] * b.m[3 + j] + a.m[i * 3 + 2] * b.m[6 + j];
        return r;
    }
    constexpr void TurnBack(const Matrix& a, float v[3]) {   /* v = a omgekeerd x v (a draait alleen) */
        const float x = v[0], y = v[1], z = v[2];
        for (int j = 0; j < 3; j++)
            v[j] = a.m[j] * x + a.m[3 + j] * y + a.m[6 + j] * z;
    }
    /* Draaien om v, zo ver als v lang is (radialen). */
    inline Matrix Rotation(const float v[3]) {
        const float angle = __builtin_sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (!(angle > 0.00001f))
            return {};
        const float x = v[0] / angle, y = v[1] / angle, z = v[2] / angle, c = __builtin_cosf(angle), s = __builtin_sinf(angle), k = 1.0f - c;
        return { { c + x * x * k, x * y * k - z * s, x * z * k + y * s, y * x * k + z * s, c + y * y * k, y * z * k - x * s,
            z * x * k - y * s, z * y * k + x * s, c + z * z * k } };
    }

    /*
     * De stand van de "controller" die het blad zo laat kantelen. Het spel neemt het verschil met de stand bij het vastpakken (grip),
     * draait de as daarvan van Link naar de wereld (link) en zet het op de stand van het blad zelf (board) ; hier dat alles terug.
     * forwardX, forwardZ : waar de camera heen kijkt.
     */
    inline Matrix SensorFor(const Lean& lean, float forwardX, float forwardZ, const Matrix& board, const Matrix& link, const Matrix& grip) {
        constexpr float Radian = 0.01745329f;
        const float right = lean.m_Right * Radian, forward = lean.m_Forward * Radian, spin = lean.m_Spin * Radian;
        float v[3] = { right * forwardX + forward * forwardZ, -spin, right * forwardZ - forward * forwardX };
        const float length = __builtin_sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), most = MostLean * Radian;
        if (length > most)
            for (float& c : v)
                c *= most / length;
        TurnBack(board, v);
        TurnBack(link, v);
        return Times(grip, Rotation(v));
    }

    /* Losse tikken van een stick : een tik is precies een plek, met rust ertussen. */
    class Ticks {
    public:
        static constexpr std::uint64_t TiltMs = 100, RestMs = 90;
        static constexpr int Most = 10;

        constexpr void Add(int n) {
            m_Queue += n;
            m_Queue = m_Queue > Most ? Most : m_Queue < -Most ? -Most : m_Queue;
        }
        constexpr void Clear() { m_Queue = 0; m_Sign = 0; m_Until = 0; }
        constexpr bool Busy(std::uint64_t now) const { return m_Queue != 0 || now < m_Until; }

        /* -1, 0 of 1. */
        constexpr int Step(std::uint64_t now) {
            if (m_Sign != 0 && now >= m_Until) {
                m_Sign = 0;
                m_Until = now + RestMs;
            }
            if (m_Sign == 0 && m_Queue != 0 && now >= m_Until) {
                m_Sign = m_Queue > 0 ? 1 : -1;
                m_Queue -= m_Sign;
                m_Until = now + TiltMs;
            }
            return m_Sign;
        }

    private:
        int m_Queue = 0, m_Sign = 0;
        std::uint64_t m_Until = 0;
    };

    class Bar {
    public:
        static constexpr std::uint64_t OpenMs = 250;    /* zolang heeft de balk nodig om open te gaan */
        static constexpr std::uint64_t CloseMs = 600;   /* na de laatste tik van het wiel */
        static constexpr std::uint64_t CalmMs = 120;    /* erna nog even geen camera */
        static constexpr int MousePerTick = 90;         /* muistellen opzij voor een plek */

        struct Out {
            std::uint64_t m_Cross = 0;   /* zelf ingedrukt te houden */
            int m_Stick = 0;             /* -1 links, 1 rechts */
            bool m_Taken = false;        /* de rechterstick is van de balk : geen camera */
        };

        constexpr bool Open() const { return m_Cross != 0; }
        /* Welke balk er nu open zou gaan, voor de vraag of er iets te kiezen is ; 0 als er niets gevraagd wordt. */
        constexpr std::uint64_t Wanted(std::uint64_t buttons, int wheel) const {
            const std::uint64_t held = buttons & CrossBars;
            if (One(held))
                return held;
            return held == 0 && wheel != 0 && m_Cross == 0 ? ((buttons & ButtonZR) != 0 ? CrossLeft : CrossRight) : 0;
        }

        /* wheel : tikken, omlaag is positief (volgende). filled : er is iets te kiezen op Wanted. */
        constexpr Out Step(std::uint64_t now, std::uint64_t buttons, int wheel, int dx, bool filled) {
            const std::uint64_t held = buttons & CrossBars, wanted = Wanted(buttons, wheel);
            if (wanted != 0 && wanted != m_Cross && (m_Cross == 0 || One(held))) {
                if (!filled) {
                    Stop(now);
                    return {};
                }
                m_Cross = wanted;
                m_Since = m_LastTick = now;
                m_Mouse = 0;
                m_Ticks.Clear();
                m_ByHand = false;
            }
            if (m_Cross == 0)
                return { 0, 0, now < m_CalmUntil };
            const bool hand = held == m_Cross;
            if (hand) {
                m_ByHand = true;
                m_Mouse += dx;
                for (; m_Mouse >= MousePerTick; m_Mouse -= MousePerTick)
                    m_Ticks.Add(1);
                for (; m_Mouse <= -MousePerTick; m_Mouse += MousePerTick)
                    m_Ticks.Add(-1);
            }
            m_Ticks.Add(wheel);
            if (wheel != 0)
                m_LastTick = now;
            const bool ready = now - m_Since >= OpenMs;
            const int stick = ready ? m_Ticks.Step(now) : 0;
            if (stick != 0)
                m_LastTick = now;
            /* Losgelaten : wat nog moet schuiven eerst afmaken, daarna meteen kiezen. */
            if (!hand && !m_Ticks.Busy(now) && now - m_LastTick >= (m_ByHand ? 0 : CloseMs) && (ready || m_ByHand)) {
                Stop(now);
                return { 0, 0, true };
            }
            return { m_Cross, stick, true };
        }

        constexpr void Reset() { *this = Bar {}; }

    private:
        static constexpr bool One(std::uint64_t cross) { return cross != 0 && (cross & (cross - 1)) == 0; }
        constexpr void Stop(std::uint64_t now) {
            if (m_Cross != 0)
                m_CalmUntil = now + CalmMs;
            m_Cross = 0;
            m_Mouse = 0;
            m_Ticks.Clear();
        }

        std::uint64_t m_Cross = 0, m_Since = 0, m_LastTick = 0, m_CalmUntil = 0;
        int m_Mouse = 0;
        bool m_ByHand = false;
        Ticks m_Ticks;
    };

    /* Alles samen, een keer per beeld. */
    struct Result {
        std::uint64_t m_Buttons = 0;   /* erbij */
        float m_X = 0.0f, m_Y = 0.0f;  /* rechterstick */
        bool m_Stick = false;          /* de rechterstick is van ons, ook als hij stilstaat */
        bool m_Camera = false;         /* de camera is van de muis : geen menu en geen keuzebalk */
        Turn m_Turn;                   /* dezelfde beweging in graden, alleen met m_Camera */
    };

    class Player {
    public:
        constexpr std::uint64_t Wanted(std::uint64_t buttons, int wheel, bool menu) const {
            return menu && !m_Bar.Open() ? 0 : m_Bar.Wanted(buttons, wheel);
        }

        /* menu : kaart, spullen of een ander scherm open. Daar geen camera ; het wiel is de rechterstick op en neer (zoomen op de kaart). */
        constexpr Result Step(std::uint64_t now, float dtMs, std::uint64_t buttons, int dx, int dy, int wheel, bool menu, bool filled, const Tuning& t) {
            Result r;
            if (menu && !m_Bar.Open()) {
                m_Camera.Reset();
                m_Menu.Add(-wheel);
                const int tick = m_Menu.Step(now);
                r.m_Y = static_cast<float>(tick);
                r.m_Stick = tick != 0;
                return r;
            }
            m_Menu.Clear();
            const auto bar = m_Bar.Step(now, buttons, wheel, dx, filled);
            r.m_Buttons = bar.m_Cross;
            if (bar.m_Taken) {
                m_Camera.Reset();
                r.m_X = static_cast<float>(bar.m_Stick);
                r.m_Stick = true;
                return r;
            }
            const bool aim = (buttons & ButtonZR) != 0;
            m_Camera.Step(dx, dy, dtMs, aim, t, r.m_X, r.m_Y);
            r.m_Camera = true;
            r.m_Turn = TurnOf(dx, dy, aim, t);
            r.m_Stick = r.m_X != 0.0f || r.m_Y != 0.0f;
            return r;
        }

        constexpr bool BarOpen() const { return m_Bar.Open(); }
        constexpr void Reset() { *this = Player {}; }

    private:
        Camera m_Camera;
        Bar m_Bar;
        Ticks m_Menu;
    };

    /* De richtingsbits die het echte spel bij een ver uitgeslagen stick ook ziet. */
    constexpr std::uint64_t StickBits(float x, float y) {
        return (x <= -0.5f ? StickRLeft : x >= 0.5f ? StickRRight : 0) | (y >= 0.5f ? StickRUp : y <= -0.5f ? StickRDown : 0);
    }

    /* Een regel van de launcher : M <x> <y> <wiel> <knoppen hex> <vast> <snelheid> <boog> <dode zone> <nadraaien> <omkeren> [<situatie> <sticks hex>].
       x, y en wiel tellen door : een gemiste regel kost niets. Met de laatste twee zijn de knoppen alles wat er in die situatie ingedrukt is
       (situation_rules.hpp) ; de launcher stuurt ze alleen naar een mod die zelf een situatie meldde. */
    struct Sample {
        std::uint32_t m_X = 0, m_Y = 0, m_Wheel = 0;
        std::uint32_t m_Buttons = 0;
        bool m_Grabbed = false;
        std::uint32_t m_Mouse = 0;   /* MouseLeft en verder */
        bool m_Bow = false, m_Whistle = false;   /* bogen kiezen en whistle sprinten, zolang de toets vast is */
        bool m_Situations = false;
        int m_Situation = 0;
        std::uint32_t m_Sticks = 0;              /* linkerstick en rechterstick, elk links, omhoog, rechts, omlaag */
        Tuning m_Tuning;
        constexpr bool operator==(const Sample&) const = default;
    };

    constexpr bool ParseLine(const char* p, const char* end, Sample& out) {
        if (end - p < 2 || p[0] != 'M' || p[1] != ' ')
            return false;
        p += 2;
        std::uint32_t v[12] = {};
        int fields = 0;
        for (int i = 0; i < 12 && (i != 10 || p < end); i++) {
            const bool hex = i == 3 || i == 11;
            const std::uint32_t base = hex ? 16 : 10;
            int digits = 0;
            for (; p < end && *p != ' '; p++, digits++) {
                const char c = *p;
                const int d = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
                if (d < 0 || digits >= 10)
                    return false;
                v[i] = v[i] * base + static_cast<std::uint32_t>(d);
            }
            if (digits == 0 || (i != 9 && i != 11 && p >= end))
                return false;
            fields = i + 1;
            if (p < end && i < 11 && ++p == end)
                return false;
        }
        if (p != end || (fields != 10 && fields != 12) || v[10] > 15 || v[11] > 0xff || v[4] > 1 || v[5] < 5 || v[5] > 1000 || v[6] < 5 || v[6] > 200 || v[7] > 60 || v[8] > 1000 || v[9] > 1)
            return false;
        out.m_X = v[0];
        out.m_Y = v[1];
        out.m_Wheel = v[2];
        out.m_Buttons = v[3] & 0xffffu;   /* alleen de gewone knoppen */
        out.m_Mouse = v[3] & MouseKeys;
        out.m_Bow = (v[3] & BowKey) != 0;
        out.m_Whistle = (v[3] & WhistleKey) != 0;
        out.m_Situations = (v[3] & Situations) != 0;
        out.m_Situation = static_cast<int>(v[10]);
        out.m_Sticks = v[11];
        out.m_Grabbed = v[4] != 0;
        out.m_Tuning = { static_cast<int>(v[5]), static_cast<int>(v[6]), static_cast<int>(v[7]), static_cast<int>(v[8]), v[9] != 0 };
        return true;
    }

}
