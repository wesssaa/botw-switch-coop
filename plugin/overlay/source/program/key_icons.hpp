#pragma once

#include <cstddef>
#include <cstdint>

/*
 * Knopplaatjes van het spel laten kloppen met waarmee deze speler speelt. De launcher vertelt welke toets of knop achter elke knop van de
 * Switch zit (icon_rules.hpp) ; wij tekenen die plaatjes zelf (icon_draw.hpp) over de geladen plaatjes van het spel heen, en zetten de
 * oude terug als het weer mag. Zonder launcher, of bij een apparaat dat hij niet kent, blijft alles zoals het spel het tekent.
 */
namespace coop::key_icons {

    /* Alles op de eigen draad van de verbinding (net_probe.cpp). */
    bool Line(const char* line, const char* end);
    void Tick();
    void Lost();

    /* Elke draad : staan de toetsen met een muisknop ernaast (icon_rules::PairSigns) nu in het lettertype ? Als icon_rules::PairMask. */
    int PairsDrawn();

    /* Speldraad : Ryujinx geeft een knop of stick door, van een controller of van het toetsenbord. */
    void Pressed();

    /* Elke draad : {A}, {ZL}, {P}, {LS}... in onze eigen tekst worden de knop of toets van deze speler (icon_words.hpp). */
    void Fill(const char* text, char* out, std::size_t cap);
    void FillPages(const char* text, int lineChars, int pageLines, char* out, std::size_t cap);

}
