#pragma once

#include <cmath>
#include <cstdint>

/*
 * Zweefrace : met het doek open vliegt iedereen even hard en daalt even snel (wens 26-12-2026), hoe ver de stick ook naar voren staat.
 * Sturen doet de speler. Zonder spelcode : tools/test_minigame_glide.cpp.
 *
 * Zelf gaat het spel naar 0,35 m per beeld (10,5 m/s) in de richting van de stick, en naar 0 als hij los staat. In het echt vloog de
 * gebruiker 8,2 tot 9,2 m/s en daalde hij 2,3 tot 3,1 m/s. Daarom meten we wat ervan komt, en sturen we bij.
 */
namespace coop::minigame_glide {

    constexpr float Speed = 11.0f, Sink = 3.5f;        /* m/s ; de poorten liggen 0,345 m lager per meter : wie slingert komt dan ook nog boven het platform uit */
    constexpr float FramesPerSecond = 30.0f;           /* de bewegingsvector van het spel telt in m per beeld van 1/30 s */
    constexpr float StickMin = 0.05f;                  /* zelfde grens als het spel */
    constexpr float TurnRate = 1.31f, TurnEase = 3.0f; /* rad/s : hooguit 75 graden per seconde, en rustig naar de goede kant toe */
    constexpr float SpeedUp = 9.0f;                    /* m/s erbij per seconde, na het openen */
    constexpr float FallBlendS = 0.5f;                 /* zo lang duurt het van vallen naar de vaste daling */
    constexpr float GainMin = 0.85f, GainMax = 1.4f, BiasMin = -3.0f, BiasMax = 5.0f;
    constexpr std::uint64_t GapMs = 400, MeasureMs = 300, SettleMs = 1200;

    inline float Wrap(float a) {
        while (a > 3.14159265f)
            a -= 6.2831853f;
        while (a < -3.14159265f)
            a += 6.2831853f;
        return a;
    }

    struct In {
        float m_Pos[3] = {};
        float m_Move[2] = {};                          /* x en z, m per beeld */
        float m_Fall = 0.0f;                           /* snelheid omhoog, m/s */
        float m_Facing = 0.0f;                         /* rad, 0 : +Z */
        float m_Stick = 0.0f, m_Way = 0.0f;            /* hoe ver, en welke kant op in de wereld (rad) */
        std::uint64_t m_Now = 0;
    };
    struct Out {
        float m_Move[2] = {};
        float m_Fall = 0.0f;
    };

    class Cruise {
    public:
        /* Elk beeld met het doek open. Een gat in de tijd (doek dicht, pauze, neergezet) : opnieuw beginnen. */
        Out Step(const In& in) {
            if (m_Last == 0 || in.m_Now - m_Last > GapMs) {
                const float move = std::hypot(in.m_Move[0], in.m_Move[1]) * FramesPerSecond;
                *this = {};
                m_Since = m_Last = m_From = in.m_Now;
                m_Heading = move > 1.0f ? std::atan2(in.m_Move[0], in.m_Move[1]) : in.m_Facing;
                m_Speed = move < Speed ? move : Speed;
                Mark(in);
            }
            float dt = static_cast<float>(in.m_Now - m_Last) / 1000.0f;
            dt = dt > 0.15f ? 0.15f : dt;
            m_Last = in.m_Now;
            Turn(in, dt);
            m_Speed = m_Speed + SpeedUp * dt < Speed ? m_Speed + SpeedUp * dt : Speed;
            Measure(in);

            Out out;
            const float move = m_Speed * m_Gain / FramesPerSecond;
            out.m_Move[0] = std::sin(m_Heading) * move;
            out.m_Move[1] = std::cos(m_Heading) * move;
            const float part = static_cast<float>(in.m_Now - m_Since) / 1000.0f / FallBlendS;
            out.m_Fall = part >= 1.0f ? -(Sink + m_Bias) : in.m_Fall + (-Sink - in.m_Fall) * part;
            return out;
        }

        float Heading() const { return m_Heading; }
        float Gain() const { return m_Gain; }
        float Bias() const { return m_Bias; }

    private:
        void Turn(const In& in, float dt) {
            if (in.m_Stick <= StickMin)
                return;
            float diff = Wrap(in.m_Way - m_Heading);
            /* Recht naar achteren : een kant kiezen en daarbij blijven. */
            if (std::fabs(diff) > 2.6f && m_Side != 0.0f && diff * m_Side < 0.0f)
                diff += 6.2831853f * m_Side;
            m_Side = diff < 0.0f ? -1.0f : 1.0f;
            float rate = std::fabs(diff) * TurnEase;
            rate = rate > TurnRate ? TurnRate : rate;
            m_Heading = Wrap(m_Heading + m_Side * rate * dt);
        }

        void Mark(const In& in) {
            m_From = in.m_Now;
            for (int i = 0; i < 3; i++)
                m_At[i] = in.m_Pos[i];
        }

        /* Wat komt er echt van ? Tegen een wand of net na het openen zegt dat niets. */
        void Measure(const In& in) {
            if (in.m_Now - m_From < MeasureMs)
                return;
            const float s = static_cast<float>(in.m_Now - m_From) / 1000.0f;
            const float real = std::hypot(in.m_Pos[0] - m_At[0], in.m_Pos[2] - m_At[2]) / s, sink = (m_At[1] - in.m_Pos[1]) / s;
            if (m_From - m_Since >= SettleMs && real > 4.0f && real < 30.0f && std::fabs(sink) < 20.0f) {
                m_Gain = Clamp(m_Gain * (1.0f + 0.35f * (Speed / real - 1.0f)), GainMin, GainMax);
                m_Bias = Clamp(m_Bias + 0.35f * (Sink - sink), BiasMin, BiasMax);
            }
            Mark(in);
        }

        static float Clamp(float v, float low, float high) { return v < low ? low : v > high ? high : v; }

        std::uint64_t m_Since = 0, m_Last = 0, m_From = 0;
        float m_Heading = 0.0f, m_Speed = 0.0f, m_Side = 0.0f;
        float m_Gain = 1.0f, m_Bias = 0.0f;
        float m_At[3] = {};
    };

}
