#pragma once

#include <cstdint>

/*
 * Fonteinen van de Grote Feeen (en de paardengod) samen : betaalt de een, dan zijn ze bij iedereen open. Het spel telt daarnaast
 * hoeveel er open zijn (FairyRevivalNum : zo ver kan kleding beter worden) en wat de volgende kost. Die twee zet alleen het
 * filmpje van wie betaalt ; hier volgen ze bij de anderen, nooit omlaag. Bedragen uit ArmorProcessingEventTag van 1.9.0.
 * Idee van SavageWind-Coop. tools/test_fountain_rules.cpp.
 */
namespace coop::fountain_rules {

    constexpr int Fairies = 4;             /* RevivalGreatFairy1-4 ; 5 is de paardengod, met een vaste prijs */
    constexpr std::int32_t HorseGodPrice = 1000;
    constexpr float HorseGodSpot[3] = { 802.0f, 186.7f, 3719.9f };
    constexpr float HorseGodRange = 60.0f;
    constexpr std::uint64_t WaitMs = 3000; /* bij wie zelf betaalt komen vlag en telling niet tegelijk */

    /* Prijs van de volgende als er zoveel open zijn ; na de laatste zet het spel hem terug op 100. */
    constexpr std::int32_t NextPrice(int open) {
        constexpr std::int32_t Prices[Fairies + 1] = { 100, 500, 1000, 10000, 100 };
        return open < 0 ? Prices[0] : open > Fairies ? Prices[Fairies] : Prices[open];
    }

    constexpr bool Behind(int open, std::int32_t counted) { return counted >= 0 && counted < open; }

    /* Zojuist aan een fontein betaald : in een gesprek ging de prijs een stap verder. 0 : nee. */
    constexpr std::int32_t Paid(bool talking, std::int32_t before, std::int32_t now) {
        if (!talking || before == now)
            return 0;
        for (int open = 0; open < Fairies; open++)
            if (before == NextPrice(open) && now == NextPrice(open + 1))
                return before;
        return 0;
    }
}
