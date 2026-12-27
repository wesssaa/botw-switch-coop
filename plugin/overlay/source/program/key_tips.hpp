#pragma once

#include "icon_rules.hpp"

#include <cstdint>

/*
 * De uitleg met een plaatje van de controller ("zo wissel je van wapen", ook in het pauzemenu) en het overzicht van de knoppen laten kloppen met
 * waarmee deze speler speelt. Net als key_icons : zelf getekend (tip_draw.hpp), over de geladen plaatjes van het spel heen, en weer
 * teruggezet als het spel het zelf mag doen.
 */
namespace coop::key_tips {

    /* Bij het starten, voor het spel loopt : een haak op de functie die een uitleg neerzet. */
    void Install();

    /* Speldraad, elk beeld : wisselde de speler van apparaat terwijl er een uitleg in beeld staat ? */
    void OnFrame();

    /* Speldraad (minigame_menu.cpp) : de bladzijde Systeem is net opgebouwd, en elk beeld dat hij er is. */
    void SystemMade(std::uintptr_t page);
    void SystemFrame(std::uintptr_t page);
    /* Speldraad (partner_ui.cpp), elk beeld dat de balken van het menu er zijn : links en rechts klikken naast A en B in de hulpbalk. */
    void FooterFrame(std::uintptr_t layout);

    /* Alles hieronder op de draad van de knopplaatjes. file : geladen bestand met plaatjes van het spel. */
    void AddFile(std::uintptr_t file);
    /* want : waarmee er nu gespeeld wordt ; pad en keys : beide sets, om vooruit te tekenen. Rekent tot `until` (us). */
    void Tick(const icon_rules::Set& want, bool keys, const icon_rules::Set& pad, const icon_rules::Set& keySet, std::uint64_t until);
    /* Elke seconde : laadde het spel zijn eigen plaatjes opnieuw ? */
    void Check();

#ifdef COOP_REMOTE_PAD
    /* Proef, speldraad (warp::DebugTravelNear, x = 9600 + code) : uitleg 0..28 van het spel laten zien, 29 weer weg. */
    bool DebugCommand(int code);
#endif

}
