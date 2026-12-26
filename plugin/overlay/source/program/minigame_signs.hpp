#pragma once

#include <cstdint>

/*
 * Bord met uitleg en een spelleider (NPC uit het spel) bij de minigames. Alleen op dit scherm en alleen zolang de minigame er is.
 *
 * Lezen en praten gaat met A. Vraagt het bord of de NPC daardoor zelf een gebeurtenis van het spel aan, dan weigeren wij die (dus geen
 * vlaggen, opdrachten of winkel van de echte NPC) en openen we het gewone tekstvenster met onze eigen tekst. Vraagt hij niets, dan
 * telt A vlak ernaast ook. Geen nieuwe haken. Nog niet in het spel gezien.
 */
namespace coop::minigame_signs {

    void OnFrame();                         /* elk beeld, speldraad, na minigame::OnFrame zijn werk deed */
    void Forget();                          /* laden : het spel heeft de acteurs al opgeruimd */

    /* Ze komen er nog aan, staan er pas net, of hij leest nog : nog niet aftellen (minigame_sign_rules.hpp). */
    bool Busy();

    /* Haak op gebeurtenissen (cutscene.cpp), voor het spel hem ziet. true : van ons, niet doorgeven. */
    bool Refuse(std::uintptr_t actor, const char* event, const char* entry);

    /* Elke draad (pad) : venster open, dan alleen A en B naar het spel. */
    bool HoldPads();
    void NoteButtons(std::uint64_t buttons);

#ifdef COOP_REMOTE_PAD
    /* Proef : 30 vlak voor het bord, 31 vlak voor de spelleider. */
    bool DebugCommand(int code);
#endif

}
