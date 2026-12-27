#pragma once

/*
 * Voorwerpen aan de partner geven vanuit het inventarismenu (het aanbod zelf : transfers.cpp, "Snel geven"). Een manier voor
 * alles : A op een voorwerp, dan "Aan <naam> geven" in het keuzemenu (Uitrusten, Eten, Vasthouden...). De layout van het spel
 * heeft daar al een vierde knop voor ; er is geen ander bestand nodig. Kan er meer dan een weg, dan wordt die regel eerst een
 * aantal, "< 5 / 200 >" : links en rechts 1, omhoog en omlaag 10, A geeft, B gaat een stap terug.
 * Alles hier draait op de draad van het menu, behalve FilterPad ; de tas zelf verandert alleen in transfers.cpp.
 */
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace coop::menu_give {

    /* Wanneer de tas voor het laatst open was zonder keuzemenu of ander venster erover (het wiel van de muis, mouse_input.cpp). */
    inline std::atomic<std::uint64_t> g_BagMs { 0 };

    /* Hooks plaatsen (bij het starten, alleen 1.9.0). */
    void Install();

    /* Padlezing : tijdens het kiezen van een aantal gaan alle knoppen behalve A en de stickklikken niet naar het spel. */
    std::uint64_t FilterPad(std::uint64_t buttons);
    /* Padlezing, na FilterPad : de linker stick gaat nu niet naar het spel. */
    bool StickTaken();

    /* Draad van het menu : uitleg onderaan tijdens het kiezen van een aantal ; anders onwaar. */
    bool HelpText(char* out, std::size_t cap);

}
