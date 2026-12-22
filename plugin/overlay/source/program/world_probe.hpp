#pragma once

/*
 * Meethulp, alleen in de testbouw COOP_TEST_KIT : schrijft in het logboek welke bomen, stammen, stronken, houtvuren,
 * vuurstandaards en vlotten verschijnen, veranderen en verdwijnen, met HashId en toestand. Verandert niets in het spel.
 */
namespace coop::world_probe {

#ifdef COOP_TEST_KIT
    /* Spelthread, elk beeld. */
    void OnFrame();
#else
    inline void OnFrame() {}
#endif

}
