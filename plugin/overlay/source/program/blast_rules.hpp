#pragma once

#include <cstdint>

/*
 * Welke bom gaf deze klap ? De bom van de partner ontploft in beide werelden (zijn eigen bom daar, een kopie hier). Wat
 * gedeeld wordt (stoot op een voorwerp in Stasis, leven van een vijand) telt alleen bij de eigenaar van de bom, anders
 * telt een bom dubbel. Zonder afhankelijkheden : na te rekenen tijdens het compileren (tools/test_blast_rules.cpp).
 */
namespace coop::blast_rules {

    constexpr int Max = 6;
    constexpr float ReachM = 9.0f; /* bol van 6 m (AtkExplode, RemoteBomb.bphysics) en ruimte voor een groot voorwerp */

    struct Blast {
        std::uint32_t m_Id = 0; /* 0 = leeg ; elke ontploffing een ander nummer */
        bool m_Partner = false;
        float m_Pos[3] = {};
    };
    struct List {
        Blast m_Items[Max] {};
    };

    /* Nummer van de ontploffing van de partner die dit deed, 0 = geen. push : richting van de klap, mag nullptr zijn. Bij
       twee bommen tegelijk telt de bom waar de klap vandaan wijst, zonder richting de dichtstbijzijnde. */
    constexpr std::uint32_t FromPartner(const List& list, const float* at, const float* push) {
        const Blast* best = nullptr;
        float bestScore = 0.0f;
        for (const Blast& b : list.m_Items) {
            if (b.m_Id == 0)
                continue;
            const float d[3] = { at[0] - b.m_Pos[0], at[1] - b.m_Pos[1], at[2] - b.m_Pos[2] };
            const float far = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            if (!(far <= ReachM * ReachM))
                continue;
            float score = -far;
            if (push != nullptr) {
                /* Teken en kwadraat van de cosinus : genoeg om te vergelijken, zonder wortel. */
                const float dot = push[0] * d[0] + push[1] * d[1] + push[2] * d[2];
                const float size = far * (push[0] * push[0] + push[1] * push[1] + push[2] * push[2]);
                score = size > 0.0f ? (dot < 0.0f ? -dot : dot) * dot / size : 0.0f;
            }
            if (best == nullptr || score > bestScore) {
                best = &b;
                bestScore = score;
            }
        }
        return best != nullptr && best->m_Partner ? best->m_Id : 0;
    }

}
