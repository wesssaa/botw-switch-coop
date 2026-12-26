#pragma once

#include <cstdint>

/*
 * De eigen schermen van het spel voor minigames, zonder haak : klok, 3-2-1, "Finish!" en "Nieuw record!". Adressen van 1.9.0, gelezen op
 * onze image ; de opdrachten Demo_MiniGameStart, Demo_MiniGameTime en Demo_MiniGameFinish van het spel roepen precies deze functies aan.
 * Alles op de speldraad. Nog niet in het spel gezien.
 */
namespace coop::minigame_screen {

    void Install();
    /*
     * Het laadscherm van het spel dicht houden tot onze baan er is. Meestal niet nodig : het spel wacht zelf al op alles wat in zijn rij
     * staat, onze stukken ook (26-12-2026). Alleen het weghalen van het scherm wacht, hooguit HoldLimitMs. Elk beeld op de speldraad ; false : gewoon, en stond hij nog dicht, dan gaat hij nu weg.
     */
    constexpr unsigned HoldLimitMs = 10000;
    void HoldLoading(bool hold);
    bool LoadingHeld();              /* elke draad : het spel wilde hem al weghalen */

    /* 3, 2, 1 en daarna "Start!". false : het scherm kan nu niet. */
    bool CountDown();
    /* Het moment waarop de speler los mag (beeld 90 van dat scherm). */
    bool Started();

    /* Elk beeld : de klok in beeld houden met deze tijd. */
    void ShowTime(std::uint32_t ms);
    void HideTime();

    bool Finish();
    /* true : "Nieuw record!", false : "Helaas...". Blijft staan tot Hide. */
    bool Outcome(bool record);
    void HideOutcome();

    /* Na laden bestaat er niets meer van. */
    void Forget();

}
