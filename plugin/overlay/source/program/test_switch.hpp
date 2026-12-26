#pragma once

#ifdef COOP_TEST_KIT

#include <atomic>

/*
 * Schakelaars voor de proefscripts (alleen in de testbouw). warp.cpp zet ze vanaf de bediening op afstand (bit 50, x = 9500..9534) ;
 * de rest leest ze op de draad van het spel. Er gaat niets naar een save.
 */
namespace coop::test_switch {

    /* Aan : geen feeen, geen Mipha, en Daruk staat op "laadt nog op". Zo komt een klap of een redding door de partner zeker aan. */
    inline std::atomic<bool> g_NoLuck { false };

    enum Command : int { Nothing, MakeBomb, BlowBomb, EquipBombArrow };
    inline std::atomic<int> g_Command { Nothing }; /* bombs.cpp voert hem uit */

    /* geldproef.sh (rupees.cpp voert het uit) : iets kopen, een fontein betalen, geld vinden, opslaan of doodgaan.
       Soort * MoneyUnit + bedrag ; 0 = niets. */
    enum Money : int { Buy = 1, PayFountain, Find, Save, Die };
    inline constexpr int MoneyUnit = 1000000;
    inline std::atomic<int> g_Money { 0 };

}

#endif
