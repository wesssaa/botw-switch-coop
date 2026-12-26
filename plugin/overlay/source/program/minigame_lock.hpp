#pragma once

#include <cstdint>

/*
 * Tijdens een minigame op slot, vanaf de startplek tot Link weer thuis is : runen (ook de motor, de camera en amiibo), de vier krachten van de
 * kampioenen, eten en gebruiken, optillen, reizen via de kaart, fluiten, en het zweefdoek als het geen zweefrace is. Het spel weigert het zelf :
 *   - zijn eigen verboden ("HeroSoulProhibition" en zo). Die vlaggen komen nooit in een save (IsSave = false in gamedata) ;
 *   - de functie die zegt of een rune nu kan, en die of hij een zweefdoek heeft, zeggen nee.
 * Er blijft dus niets achter : na afloop gaan de verboden er weer af, en na een crash zijn ze er nooit geweest.
 */
namespace coop::minigame_lock {

    void Install();
    /* Speldraad, elk beeld. glider : het zweefdoek mag (zweefrace). */
    void OnFrame(bool on, bool glider);
    /* Elke draad (pad) : L, en omhoog en omlaag van de pijltjes gaan niet naar het spel ; in een open menu wel. */
    std::uint64_t FilterPad(std::uint64_t buttons);

#ifdef COOP_REMOTE_PAD
    void DebugTell();                /* stand in het logboek */
    void DebugOpenPad(bool open);    /* knoppen toch doorlaten : zo is te zien dat het spel zelf weigert */
#endif

}
