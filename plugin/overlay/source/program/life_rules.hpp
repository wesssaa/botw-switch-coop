#pragma once

#include <cstdint>

/*
 * Leven van een vijand als beide spelers hem tegelijk raken.
 *
 * LIFE noemt alleen wat er bij de afzender overbleef. Raken wij hem in dezelfde tel ook, dan ging een van de twee klappen
 * verloren : 100 - 20 hier en 100 - 30 daar werd 70 in plaats van 50. Met CAP LIFE staat er bij een klap van de speler zelf
 * ook het leven van ervoor bij, dus hoeveel eraf ging. Dat telt alleen op als onze speler hem net ook sloeg : een vat dat in
 * beide werelden ontploft of een val van een rots gaat er niet twee keer af. Zelfde regel in de server (relay.py, life_stored).
 */
namespace coop::life_rules {

    inline constexpr std::uint64_t ActionUs = 2000000;   /* zo kort na een actie van onze speler is het zijn klap ; keuze */
    inline constexpr std::uint64_t TogetherUs = 2000000; /* zo kort na onze klap telt die van de partner er nog bij ; keuze */

    inline constexpr int MaxLife = 1000000;

    struct Pending {
        int m_Life = -1; /* laagste leven dat de partner meldde, -1 = niets */
        int m_Hits = 0;  /* wat zijn klappen er samen afhaalden */

        /* before : leven voor de klap, 0 = onbekend (oudere mod, bewaarde stand, geen klap van de speler). */
        constexpr void Add(int life, int before) {
            if (m_Life < 0 || life < m_Life)
                m_Life = life;
            if (before > life && before <= MaxLife && m_Hits <= MaxLife) /* een kapot bericht telt niet mee */
                m_Hits += before - life;
        }

        /* Leven dat onze kopie moet krijgen. Alleen een echte dood bij de partner geeft 0 : samen opgeteld blijft er 1 over
           en maakt de volgende klap het af, dus er is nooit een dood of buit te veel. */
        constexpr int Target(int life, bool both) const {
            int target = m_Life;
            if (both && life - m_Hits < target)
                target = life - m_Hits;
            return target < 1 && m_Life > 0 ? 1 : target;
        }
    };

}
