#pragma once

#include "mouse_rules.hpp"

#include <cstdint>

/*
 * De muis in de menu's, zonder spelcode (tools/test_mouse_rules.cpp). Het spel heeft geen aanwijzer en geen aanraakscherm : bewegen schuift
 * de keuze een vak op (de linkerstick, een tik per vak), links is A, rechts is B, de zijknoppen zijn L en R en het wiel gaat op en neer.
 * Op de kaart schuift de muis de kaart zelf en zoomt het wiel (omhoog is dichterbij) ; in de tas is het wiel de vorige of volgende categorie.
 * In het gewone spel verandert hier niets.
 */
namespace coop::mouse {

    /* None : gewoon spelen. */
    enum class Screen { None, Talk, Menu, Map };

    /* Schermen van het spel waar je iets kiest zonder dat het pauzemenu open is ; m_Index : plek in zijn lijst (main+0x1d4e3e8). */
    struct Choice {
        int m_Index;
        const char* m_Name;
        bool m_Always;   /* ook als het spel verder gewoon loopt */
    };
    inline constexpr Choice Choices[] = { { 14, "titelscherm", false }, { 48, "game over", true }, { 11, "nieuw voorwerp", false }, { 19, "winkel", false }, { 20, "winkel", false },
        { 21, "winkel", false }, { 23, "stal", false }, { 49, "moeilijkheid", false }, { 50, "saves overzetten", false }, { 52, "opties", false }, { 53, "amiibo", false },
        { 55, "controllers", false }, { 56, "venster", false }, { 57, "venster", false }, { 63, "DLC", false }, { 79, "tekst typen", false }, { 92, "controllers", false } };

    /* Is er iets te kiezen buiten het pauzemenu ? Loopt het spel gewoon (free), dan telt zo'n scherm niet mee : een klik moet dan altijd een slag
       blijven. Zonder Link (titelscherm, laden) valt er niets te slaan en is het altijd ja. Geeft de naam voor het logboek, of nullptr. */
    template <typename Open>
    constexpr const char* ChoiceOpen(bool player, bool free, Open&& open) {
        for (const auto& choice : Choices)
            if ((choice.m_Always || !free) && open(choice.m_Index))
                return choice.m_Name;
        return player ? nullptr : "titelscherm of laden";
    }

    /* De snelle keuzebalk (wapens, runes) meldt het spel ook als menu : zo'n menu hoort bij het spelen. */
    class ScreenWatch {
    public:
        static constexpr std::uint64_t BarMs = 600;   /* zo lang na de balk kan de melding nog komen */

        constexpr Screen Step(std::uint64_t now, bool menu, bool map, bool talk, bool bar) {
            if (bar)
                m_BarUntil = now + BarMs;
            if (!menu)
                m_FromBar = false;
            else if (!m_Was)
                m_FromBar = now < m_BarUntil;
            m_Was = menu;
            return menu ? (m_FromBar || bar ? Screen::None : map ? Screen::Map : Screen::Menu) : talk ? Screen::Talk : Screen::None;
        }

    private:
        std::uint64_t m_BarUntil = 0;
        bool m_Was = false, m_FromBar = false;
    };

    /*
     * Wat een muisknop doet, ligt vast op het moment van indrukken en blijft zo tot loslaten. Een klik in een menu wordt dus nooit alsnog een slag
     * of een schot als het menu dichtgaat, en wie met de boog gericht het menu opent, houdt zijn knop gewoon vast.
     *
     * De launcher stuurt al de knop van het spel die bij de muisknop hoort (m_Buttons), samen met de muisknop zelf (m_Mouse). Wat er tegelijk
     * met de muisknop bij komt, hoort bij hem ; de toetsen van het toetsenbord blijven zo gewoon werken. Een oudere launcher stuurt de
     * muisknop niet : dan nemen we zijn standaard aan (Y, ZR, ZL, L).
     */
    class Clicks {
    public:
        static constexpr std::uint64_t GuardMs = 300;   /* na het sluiten van een menu telt een nieuwe klik nog even niet */
        static constexpr std::uint64_t ButtonA = 1u << 0, ButtonB = 1u << 1, ButtonY = 1u << 3, ButtonL = 1u << 6, ButtonR = 1u << 7,
            ButtonZL = 1u << 8;
        enum class Role : std::uint8_t { Up, Play, Menu, Dead };

        /* De knoppen van de launcher, zoals het spel ze moet krijgen. */
        constexpr std::uint64_t Step(std::uint64_t now, Screen screen, std::uint32_t buttons, std::uint32_t mouse) {
            m_Real |= mouse != 0;
            if (!m_Real)
                mouse = ((buttons & ButtonY) != 0 ? MouseLeft : 0) | ((buttons & ButtonZR) != 0 ? MouseRight : 0)
                    | ((buttons & ButtonZL) != 0 ? MouseBack : 0) | ((buttons & ButtonL) != 0 ? MouseForward : 0);
            if (screen != Screen::None)
                m_GuardUntil = now + GuardMs;
            const bool menu = screen != Screen::None, guard = !menu && now < m_GuardUntil;
            std::uint32_t fresh = buttons & ~m_Before, away = 0, add = 0;
            m_Before = buttons;
            for (int i = 0; i < Count; i++) {
                Button& b = m_Buttons[i];
                const std::uint32_t bit = MouseLeft << i;
                if ((mouse & bit) == 0) {
                    b = {};
                    continue;
                }
                if (b.m_Role == Role::Up) {
                    b.m_Role = menu ? Role::Menu : guard ? Role::Dead : Role::Play;
                    b.m_Gives = m_Real ? fresh : Usual[i];
                    fresh &= ~b.m_Gives;
                }
                if (b.m_Role == Role::Menu && !menu)
                    b.m_Role = Role::Dead;
                if (b.m_Role == Role::Play || (b.m_Role == Role::Menu && Instead[i] == 0))
                    continue;   /* de middelste knop houdt in een menu zijn eigen knop : vasthouden is daar nee zeggen */
                away |= b.m_Gives;
                if (b.m_Role == Role::Menu)
                    add |= Instead[i];
            }
            return (buttons & ~away) | add;
        }

        constexpr Role Left() const { return m_Buttons[0].m_Role; }
        constexpr Role Right() const { return m_Buttons[1].m_Role; }

    private:
        static constexpr int Count = 5;
        /* Links, rechts, midden, zijknop terug, zijknop vooruit. */
        static constexpr std::uint32_t Instead[Count] = { ButtonA, ButtonB, 0, ButtonL, ButtonR };
        static constexpr std::uint32_t Usual[Count] = { ButtonY, ButtonZR, 0, ButtonZL, ButtonL };
        struct Button {
            Role m_Role = Role::Up;
            std::uint32_t m_Gives = 0;
        };
        Button m_Buttons[Count] = {};
        std::uint32_t m_Before = 0;
        std::uint64_t m_GuardUntil = 0;
        bool m_Real = false;
    };

    /*
     * Bewegen in vakken. Wie schuin beweegt gaat de kant op die het verst was, en elk vak begint weer bij nul. Er wachten hooguit twee vakken :
     * een ruk schiet niet door, en stil is stil.
     */
    class Slide {
    public:
        static constexpr float PerPlace = 120.0f;             /* muistellen voor een vak, bij snelheid 100 */
        static constexpr int MostWaiting = 2, MostWheel = 10;
        static constexpr std::uint64_t CalmMs = 200;          /* net open : de beweging van het rondkijken telt niet */
        static constexpr std::uint64_t ForgetMs = 250;        /* zo lang stil : een half vak vervalt */

        struct Out { int m_X = 0, m_Y = 0; };                 /* de linkerstick : 1 is rechts en omhoog */

        constexpr void Open(std::uint64_t now) {
            *this = Slide {};
            m_CalmUntil = now + CalmMs;
        }

        constexpr Out Step(std::uint64_t now, int dx, int dy, int wheel, int speed) {
            if (now < m_CalmUntil)
                dx = dy = 0;
            if (dx != 0 || dy != 0)
                m_MovedAt = now;
            else if (now - m_MovedAt > ForgetMs)
                m_X = m_Y = 0.0f;
            const float scale = static_cast<float>(speed) / 100.0f;
            m_X += static_cast<float>(dx) * scale;
            m_Y -= static_cast<float>(dy) * scale;
            const bool side = Abs(m_X) >= Abs(m_Y);
            const float far = side ? m_X : m_Y;
            if (const int places = static_cast<int>(far / PerPlace); places != 0) {
                Push(side, places, MostWaiting);
                m_X = m_Y = 0.0f;
            }
            if (wheel != 0)
                Push(false, -wheel, MostWheel);
            /* Een tegelijk naar de stick : wat nog wacht kan dan altijd nog vervallen. */
            if (m_Waiting != 0 && m_Tick == 0 && !m_Ticks.Busy(now)) {
                const int one = m_Waiting > 0 ? 1 : -1;
                m_Ticks.Add(one);
                m_Waiting -= one;
                m_TickSide = m_Side;
            }
            m_Tick = m_Ticks.Step(now);
            return m_TickSide ? Out { m_Tick, 0 } : Out { 0, m_Tick };
        }

    private:
        /* Een andere kant op : wat er nog wachtte vervalt. */
        constexpr void Push(bool side, int places, int most) {
            if (side != m_Side || (places > 0) != (m_Waiting > 0))
                m_Waiting = 0;
            m_Side = side;
            m_Waiting += places;
            m_Waiting = m_Waiting > most ? most : m_Waiting < -most ? -most : m_Waiting;
        }

        Ticks m_Ticks;
        float m_X = 0.0f, m_Y = 0.0f;
        int m_Waiting = 0, m_Tick = 0;
        bool m_Side = false, m_TickSide = false;
        std::uint64_t m_CalmUntil = 0, m_MovedAt = 0;
    };

    /* In de tas : een tik van het wiel is een categorie verder (de rechterstick opzij), omlaag is de volgende. */
    class Category {
    public:
        static constexpr int MostWaiting = 3;

        constexpr void Reset() { *this = Category {}; }
        constexpr bool Busy(std::uint64_t now) const { return m_Waiting != 0 || m_Ticks.Busy(now); }

        /* -1 links, 1 rechts. */
        constexpr int Step(std::uint64_t now, int wheel) {
            if (wheel != 0) {
                if ((wheel > 0) != (m_Waiting > 0))
                    m_Waiting = 0;
                m_Waiting += wheel;
                m_Waiting = m_Waiting > MostWaiting ? MostWaiting : m_Waiting < -MostWaiting ? -MostWaiting : m_Waiting;
            }
            if (m_Waiting != 0 && !m_Ticks.Busy(now)) {
                const int one = m_Waiting > 0 ? 1 : -1;
                m_Ticks.Add(one);
                m_Waiting -= one;
            }
            return m_Ticks.Step(now);
        }

    private:
        Ticks m_Ticks;
        int m_Waiting = 0;
    };

    /*
     * De kaart. Het spel rekent elk beeld : midden += stick x snelheid x beeldduur / zoom. Met de stick zijn dat maar 6 tot 9,5 punten per beeld,
     * en ligt de stick stil dan springt de kaart terug naar het icoon onder de aanwijzer. Daarom gaat de afstand van de muis er in een keer in,
     * als een "stick" die precies zo ver schuift : overal evenveel op het scherm, hoe ver er ook ingezoomd is.
     */
    constexpr float PanPerCount = 0.5f;        /* punten (het scherm is er 1280 breed) per muistel, bij snelheid 100 : 3 cm bij 800 dpi is ruim een derde */
    constexpr float MostPan = 640.0f;          /* hooguit een half scherm in een beeld */
    constexpr float RestPan = 0.0001f;         /* schuift niets, maar het spel ziet een stick en trekt de kaart niet naar een icoon */
    constexpr std::uint64_t PanRestMs = 250;   /* zo lang na de laatste beweging ; daarna mag het spel het icoon pakken */

    /* units : punten op het scherm. step : snelheid x beeldduur van het spel. */
    constexpr float PanStick(float units, float step) { return step > 0.0001f ? Clamp(units, -MostPan, MostPan) / step : 0.0f; }

    /* Staat er een venster over de kaart (stempels), dan vraagt het spel niet meer om te schuiven : de muis gaat dan weer per vak. */
    constexpr std::uint64_t MapAskMs = 500;
    constexpr bool MapSlides(std::uint64_t now, std::uint64_t openedMs, std::uint64_t askedMs) {
        const std::uint64_t last = openedMs > askedMs ? openedMs : askedMs;
        return now < last + MapAskMs;
    }

}
