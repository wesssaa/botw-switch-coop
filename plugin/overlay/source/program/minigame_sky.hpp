#pragma once

/*
 * In een minigame is het altijd dag en helder, met zo min mogelijk mist, en alleen op dit scherm. De server hoort er niets van
 * (minigame_guard) en zijn tijd en weer wachten zolang (world_sync, sky_sync). Erna laadt het spel de gewone save, dus tijd, dag en
 * weer kloppen dan vanzelf weer. Geen eigen haak. Nog niet in het spel gezien.
 */
namespace coop::minigame_sky {

    bool On();        /* elke draad */
    void OnFrame();   /* elk beeld, speldraad */

}
