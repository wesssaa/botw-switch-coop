#pragma once

#include <atomic>

#include "flags.hpp"

/*
 * Een bloedmaan voor de hele sessie (klacht van 23-12-2026 : de host had hem alleen, de vriend die later kwam kreeg een eigen).
 * De relay weet wanneer de laatste was (CAP MOON in tools/relay.py). Loopt onze wereld achter, dan werken wij haar stil bij :
 * timer en rode dag meteen, en de vlaggen (vijanden, wapens, voorwerpen) langs de eigen wisbeurt van het spel :
 *
 * - bij het volgende laadscherm (TimeMgr+0x151, zo doet het spel het zelf na slapen buiten de open wereld) ;
 * - of eerder, op een rustig moment : geen gevecht, menu, tussenfilm of opslag (main+0xd4ec20).
 *
 * Zonder filmpje. Vijanden die in dit geladen gebied net verslagen zijn blijven weg tot het gebied opnieuw laadt (het spel
 * onthoudt dat per voorwerp en haalt dat alleen in zijn filmpje weg) ; een levende vijand merkt er niets van.
 */
namespace coop::moon_sync {

    struct Order {
        int   m_Kind = 0;     /* 1 : ook hier een rode dag, 2 : wij missen een bloedmaan */
        float m_Timer = 0.0f; /* die van de sessie */
        int   m_Day = 0;      /* bij 1 */
    };
    inline coop::flags::Queue<Order, 16> g_Orders; /* netthread -> spelthread */

    inline std::atomic<bool> g_Cap { false }; /* CAP MOON 1 : deze relay houdt de bloedmaan bij */
    inline std::atomic<bool> g_Red { false }; /* rode dag hier ; de netthread stuurt het voor elke TIME */

    /* Spelthread, elk beeld, voor flags::OnFrame. */
    void OnFrame();
    /* Waar : de vlaggen gaan nu op 0 door de bloedmaan. Dat melden wij in een keer (MOON), niet per vlag. Spelthread. */
    bool Clearing();
    /* flags.cpp las alle vlaggen een keer. Spelthread. */
    void OnFlagsRead();

}
