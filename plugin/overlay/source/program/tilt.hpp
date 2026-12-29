#pragma once

#include "tilt_rules.hpp"

#include <cstddef>
#include <cstdint>

/*
 * Kantelpuzzels voor wie geen bewegingssensor heeft : zes heiligdommen (013, 015, 030, 039, 040 en 048). De linkerstick doet het dan voor, en de
 * uitleg daarover komt in beeld. mouse_input.cpp geeft het blad de stand (OnSensor), gyro.cpp vertelt de partner hoe het blad staat.
 */
namespace coop::tilt {

    /* Bij het starten : meekijken met wat de bewegingssensoren van de controllers meten. */
    void Install();

    /* Speldraad (input_inject.cpp), elke lezing van een verbonden controller : de linkerstick, omhoog positief, tot 32767. */
    void NoteStick(int x, int y);

    /* De draad die het blad rekent, elk beeld dat Link een bord vasthoudt. fresh : net vastgepakt. */
    Lean HeldStick(std::uint64_t now, bool fresh, Kind kind);
    SensorWatch::State Sensor(std::uint64_t now);

    /* Speldraad (gyro.cpp). distance : meters tot het dichtstbijzijnde bord, onder nul : geen in de buurt. */
    void OnFrame(float distance);

    /* Elke draad : de korte uitleg voor onder de minimap. false : niets te tonen. */
    bool HintText(char* out, std::size_t cap);

    /* Elke draad : wat er onderin beeld moet staan in plaats van « Bewegen » met het plaatje van een bewegende controller. Zolang je het bord
       vasthoudt verbergt het spel de banner en de minimap, die regel niet. false : er is een sensor, of geen bord in de buurt. */
    bool GuideText(char* out, std::size_t cap);

}
