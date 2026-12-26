#pragma once

#include <cstdint>

/*
 * Schoten van een Guardian die wij volgen : die halen we hier weg. Zuivere regels, zonder het spel ; nagerekend door
 * tools/test_beam_rules.cpp.
 *
 * Een schot in rust zit precies op zijn schutter (0,00 m, elke keer in de logboeken) en mag nooit weg : dan is de Guardian zijn
 * wapen kwijt. Een echt schot begon op 1,0 tot 4,5 m. Staat een speler er vlak voor, dan kan het schot in het lijf van de kopie
 * blijven steken, dichterbij dan 1 m, en bleef het daar hangen (idee : BOTW-COOP-PC, NOTICE).
 */
namespace coop::beam_rules {

    inline constexpr float         OwnRadius = 1.0f;   /* dichterbij : nog geen schot, tenzij het blijft hangen */
    inline constexpr float         RestRadius = 0.4f;  /* zo dicht op de schutter : in rust (loopt hij, dan loopt het een beeld achter) */
    inline constexpr float         StillM = 0.05f;
    inline constexpr std::uint64_t StuckUs = 1000000;

    /* Hangt dit schot naast zijn schutter stil in de lucht ? */
    class Stuck {
    public:
        constexpr bool See(std::uintptr_t actor, const float pos[3], float ownerDist, std::uint64_t nowUs) {
            const float dx = pos[0] - m_Pos[0], dy = pos[1] - m_Pos[1], dz = pos[2] - m_Pos[2];
            if (actor != m_Actor || ownerDist < RestRadius || dx * dx + dy * dy + dz * dz > StillM * StillM) {
                m_Actor = actor;
                m_SinceUs = nowUs;
                for (int i = 0; i < 3; i++)
                    m_Pos[i] = pos[i];
                return false;
            }
            return nowUs - m_SinceUs >= StuckUs;
        }
        constexpr std::uintptr_t Actor() const { return m_Actor; }

    private:
        std::uintptr_t m_Actor = 0;
        float          m_Pos[3] = {};
        std::uint64_t  m_SinceUs = 0;
    };

}
