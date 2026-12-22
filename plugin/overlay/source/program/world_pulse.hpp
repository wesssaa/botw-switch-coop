#pragma once

#include <cstdint>

/*
 * Staat de wereld van deze speler stil (menu, tussenfilm, game over) ? Het spel blijft dan beelden maken en onze plugin
 * blijft dus zenden, maar de vijanden bewegen niet. Herkend aan de dagklok en de bloedmaantimer : in het spel gaan die
 * elk beeld een klein stapje vooruit, in een menu blijven ze staan (NOTES 5.23 en essai bw2). Een grote sprong telt
 * niet : zo neemt een speler in het menu de klok van de sessie over (essai kb).
 * Alleen waar de klok in dit bezoek al gelopen heeft : in een Divine Beast staat hij altijd stil.
 */
namespace coop {

    class WorldPulse {
    public:
        static constexpr float         MaxStep = 0.5f;  /* gewone stap ~0,008 per beeld ; overnemen begint bij 1 */
        static constexpr std::uint64_t StillMs = 500;
        static constexpr int           KnownSteps = 30;

        /* Een keer per beeld ; waar als de wereld stilstaat. */
        constexpr bool Update(std::uint64_t nowMs, std::uint64_t visit, float time, float moon) {
            if (visit != m_Visit) {
                m_Visit = visit;
                m_Steps = 0;
                m_StepMs = nowMs;
            } else if (Step(time - m_Time) || Step(moon - m_Moon)) {
                m_Steps += m_Steps < KnownSteps;
                m_StepMs = nowMs;
            }
            m_Time = time;
            m_Moon = moon;
            return m_Steps >= KnownSteps && nowMs - m_StepMs > StillMs;
        }

    private:
        static constexpr bool Step(float d) { return d > 0.0f && d < MaxStep; }

        std::uint64_t m_Visit = 0;
        std::uint64_t m_StepMs = 0;
        float m_Time = 0.0f;
        float m_Moon = 0.0f;
        int   m_Steps = 0;
    };

}
