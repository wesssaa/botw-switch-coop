#pragma once

/*
 * Voorwerpen aan de partner geven vanuit het inventarismenu (het aanbod zelf : transfers.cpp, "Snel geven").
 *  - Rechter stick indrukken in het inventarisscherm (die knop doet daar niets in het spel) : het aangewezen voorwerp ; nog
 *    eens drukken = een meer. Houdt Link materialen vast (Vasthouden, tot 5) : die gaan terug in de tas en worden samen
 *    in een keer aangeboden.
 *  - Het keuzemenu van een voorwerp (Uitrusten, Eten, Vasthouden...) krijgt een extra regel "Aan <naam> geven". De layout
 *    van het spel heeft daar al een vierde knop voor ; er is geen ander bestand nodig.
 * Alles hier draait op de draad van het menu ; de tas zelf verandert alleen in transfers.cpp.
 */
namespace coop::menu_give {

    /* Hooks plaatsen (bij het starten, alleen 1.9.0). */
    void Install();

}
