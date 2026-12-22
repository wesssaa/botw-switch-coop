#pragma once

#include <cstdint>

#include "flags.hpp"

/*
 * Quests samen (wens van de gebruiker, 22-12-2026). De queststappen zelf zijn vlaggen van groep 5 (tools/build_sync_flags.py)
 * en gaan via flags.cpp en de relay. Hier de beloning : krijgt iemand iets in het gesprek of filmpje waarin een queststap
 * verandert, dan krijgt de ander hetzelfde, want bij hem speelt dat gesprek niet meer.
 *
 * - QRWD <vlag> <naam> <soort> <waarde> <aantal>. De relay bewaart hem bij de vlag en stuurt hem na de vlaggen van STATE mee,
 *   dus ook wie er later bij komt krijgt hem.
 * - De ander neemt hem alleen aan als HIJ die vlag van de partner kreeg (OnRemoteStep). Had hij de stap al zelf gedaan, dan
 *   heeft hij de beloning ook al. Laadt hij een oudere save, dan komt de vlag opnieuw en de beloning ook : precies een keer.
 * - Tas vol : blijft wachten en wordt opnieuw geprobeerd.
 * - Kleding, sleutelvoorwerpen en rupees gaan al langs een andere weg (item_share.hpp, rupees.hpp).
 */
namespace coop::quest_share {

    struct Msg {
        std::uint32_t m_Flag = 0;
        char          m_Name[48] = {};
        int           m_Type = -1;
        int           m_Value = 0; /* duurzaamheid van een wapen */
        int           m_Count = 0;
    };

    inline coop::flags::Queue<Msg, 64> g_Outgoing;  /* speldraad -> netwerkdraad */
    inline coop::flags::Queue<Msg, 128> g_Incoming; /* netwerkdraad -> speldraad */

    /* Alles hieronder : speldraad. */
    void OnFrame();
    /* Een queststap (groep 5) ging hier in het eigen spel aan / is hier aangezet omdat de partner hem deed. */
    void OnLocalStep(std::uint32_t flag);
    void OnRemoteStep(std::uint32_t flag);
    /* Eigen kist open : wat er dan in de tas komt is geen beloning (kisten zijn per speler). */
    void OnChestOpened();
    /* De tas wordt net vergeleken (gesprek tot 2,5 s erna) : nu geen voorwerp van de partner erbij, dat leek een beloning. */
    bool Measuring();

}
