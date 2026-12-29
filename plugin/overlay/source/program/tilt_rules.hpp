#pragma once

#include "mouse_rules.hpp"

#include <cstdint>
#include <cstring>

/*
 * Kantelpuzzels zonder bewegingssensor (tilt.cpp), zonder spelcode : tools/test_tilt_rules.cpp. De linkerstick, en dus ook de toetsen om te
 * lopen, zet de stand van het blad ; los is terug naar recht. Een echte sensor gaat voor : de stick telt er alleen bij zolang hij gebruikt wordt.
 */
namespace coop::tilt {

    using coop::mouse::Lean;
    using coop::mouse::Matrix;

    /* Club : hangt onder zijn draaipunt (Katosa Aug). Hammer : staat erboven (Kaam Ya'tak). */
    enum class Kind : std::uint8_t { Board, Club, Hammer };
    inline constexpr const char* Names[] = { "blad", "golfclub", "hamer" };

    constexpr const char* BoardActor = "DungeonRotateTagGyro", *ClubActor = "DungeonRotateTagGyroPutter", *HammerActor = "DungeonRotateTagGyroHammer",
        *TerminalActor = "SwitchGyroTilt";

    inline bool IsPuzzle(const char* name) {
        return std::strcmp(name, BoardActor) == 0 || std::strcmp(name, ClubActor) == 0 || std::strcmp(name, HammerActor) == 0;
    }
    inline Kind KindOf(const char* name) {
        return std::strcmp(name, ClubActor) == 0 ? Kind::Club : std::strcmp(name, HammerActor) == 0 ? Kind::Hammer : Kind::Board;
    }

    /*
     * De stick geeft hoe scheef, niet hoe snel. Half is een kwart van het verste (precies werken), en het gaat rustig : een toets is altijd de
     * volle uitslag, dus daarmee bepaalt hoe lang hij vast is hoe scheef het wordt. Slaan met de club of de hamer gaat veel vlotter.
     */
    class Stick {
    public:
        static constexpr float Dead = 0.2f;
        static constexpr float MostBoard = 90.0f, MostSwing = 80.0f;                       /* graden */
        static constexpr float BoardSpeed = 40.0f, BoardBack = 80.0f, SwingSpeed = 240.0f; /* graden per seconde */
        static constexpr float MostStep = 0.1f;                                            /* seconden : na een hapering geen sprong */

        constexpr void Reset() { m_Right = m_Forward = 0.0f; }

        /* x, y : -1 tot 1, y omhoog. */
        constexpr Lean Step(float seconds, float x, float y, Kind kind) {
            const float length = coop::mouse::Length(x, y);
            const bool used = length > Dead, swing = kind != Kind::Board;
            float right = 0.0f, forward = 0.0f;
            if (used) {
                const float part = coop::mouse::Clamp((length - Dead) / (0.95f - Dead), 0.0f, 1.0f);
                const float far = part * part * (swing ? MostSwing : MostBoard) / length;
                right = x * far;
                forward = y * far;
            }
            const float step = coop::mouse::Clamp(seconds, 0.0f, MostStep) * (swing ? SwingSpeed : used ? BoardSpeed : BoardBack);
            const float dx = right - m_Right, dy = forward - m_Forward, way = coop::mouse::Length(dx, dy);
            if (way <= step) {
                m_Right = right;
                m_Forward = forward;
            } else {
                m_Right += dx * step / way;
                m_Forward += dy * step / way;
            }
            return { m_Right, m_Forward, 0.0f };
        }

    private:
        float m_Right = 0.0f, m_Forward = 0.0f;
    };

    /* De kop van de club hangt : andersom kantelen, dan gaat de kop de kant op van de stick. */
    constexpr Lean Toward(Lean lean, Kind kind) {
        return kind == Kind::Club ? Lean { -lean.m_Right, -lean.m_Forward, lean.m_Spin } : lean;
    }

    constexpr bool Still(const Lean& lean) { return lean.m_Right == 0.0f && lean.m_Forward == 0.0f && lean.m_Spin == 0.0f; }

    /* Een echte draaiing ? Zonder sensor geeft Ryujinx alleen nullen. */
    constexpr bool IsRotation(const Matrix& a) {
        for (int i = 0; i < 3; i++)
            for (int j = i; j < 3; j++) {
                const float dot = a.m[i * 3] * a.m[j * 3] + a.m[i * 3 + 1] * a.m[j * 3 + 1] + a.m[i * 3 + 2] * a.m[j * 3 + 2];
                if (!(dot > (i == j ? 0.95f : -0.05f) && dot < (i == j ? 1.05f : 0.05f)))
                    return false;
            }
        return true;
    }

    /* De stand van de "controller" : wat de stick vraagt bovenop wat de sensor zelf deed sinds het vastpakken. real gelijk aan grip : geen sensor. */
    inline Matrix SensorWith(const Lean& lean, float forwardX, float forwardZ, const Matrix& board, const Matrix& link, const Matrix& grip, const Matrix& real) {
        Matrix back;
        for (int i = 0; i < 9; i++)
            back.m[i] = grip.m[i % 3 * 3 + i / 3];
        return coop::mouse::Times(coop::mouse::SensorFor(lean, forwardX, forwardZ, board, link, grip), coop::mouse::Times(back, real));
    }

    /* Heeft een van de controllers een bewegingssensor ? Een echte meet altijd de zwaartekracht ; zonder staat er overal nul. */
    class SensorWatch {
    public:
        enum class State { Unknown, Missing, Works };
        static constexpr float Least = 0.1f;                      /* g */
        static constexpr std::uint64_t LostMs = 1000, SureMs = 2000;

        constexpr void Read(std::uint64_t now, const float g[3]) {
            if (m_First == 0)
                m_First = now;
            m_Last = now;
            if (g[0] * g[0] + g[1] * g[1] + g[2] * g[2] > Least * Least)
                m_Felt = now;
        }
        constexpr State Now(std::uint64_t now) const {
            if (m_Felt != 0 && now < m_Felt + LostMs)
                return State::Works;
            return m_First != 0 && now >= m_First + SureMs && now < m_Last + LostMs ? State::Missing : State::Unknown;
        }

    private:
        std::uint64_t m_First = 0, m_Last = 0, m_Felt = 0;
    };

    /*
     * Wanneer komt de uitleg ? Bij het vastpakken, en zonder sensor ook al bij het bord. Bij het bord hooguit een keer per bezoek ; en nooit twee
     * keer hetzelfde binnen AgainMs, ook niet als iemand het bord telkens loslaat.
     */
    class Hint {
    public:
        enum class Say { Nothing, Near, Held };
        static constexpr float NearM = 5.0f, GoneM = 25.0f;
        static constexpr std::uint64_t AgainMs = 60000, ShowMs = 8000;

        constexpr void Left() { m_Near = false; }

        /* distance : tot het dichtstbijzijnde bord in meters, onder nul : er is er geen. */
        constexpr Say Step(std::uint64_t now, bool held, float distance, bool missing) {
            const bool grabbed = held && !m_Held;
            m_Held = held;
            if (distance < 0.0f || distance > GoneM)
                m_Near = false;
            if (grabbed) {
                m_Near = true;                       /* hij weet het nu */
                if (m_SaidHeld != 0 && now < m_SaidHeld + AgainMs)
                    return Say::Nothing;
                m_SaidHeld = now;
                return Say::Held;
            }
            if (held || !missing || m_Near || distance < 0.0f || distance > NearM)
                return Say::Nothing;
            m_Near = true;
            return Say::Near;
        }

    private:
        bool m_Held = false, m_Near = false;
        std::uint64_t m_SaidHeld = 0;
    };

    /* {LS} en {RS} worden de toetsen of de stick van deze speler (icon_words.hpp). Met de langste namen nog net in de banner (46 tekens). */
    constexpr const char* Text(Hint::Say say, Kind kind, bool mouse, bool english) {
        if (say == Hint::Say::Near)
            return english ? "No motion sensor? Use {LS}" : "Geen bewegingssensor? Gebruik {LS}";
        if (kind != Kind::Board)
            return english ? (mouse ? "Swing it with {LS} or {RS}" : "Swing it with {LS}") : (mouse ? "Zwaai met {LS} of {RS}" : "Zwaai met {LS}");
        return english ? (mouse ? "Tilt it with {LS} or {RS}" : "Tilt it with {LS}") : (mouse ? "Kantel het blad met {LS} of {RS}" : "Kantel het blad met {LS}");
    }
    /* Onderin beeld, waar het spel « Bewegen » zet : er passen maar 18 tekens (gezien 28-12-2026). */
    constexpr const char* Guide(bool english) { return english ? "Use {LS}" : "Met {LS}"; }
    /* Onder de minimap (24 tekens), zolang de uitleg nieuw is. */
    constexpr const char* Short(Kind kind, bool english) {
        return kind == Kind::Board ? (english ? "Tilt: {LS}" : "Kantel: {LS}") : (english ? "Swing: {LS}" : "Zwaai: {LS}");
    }

}
