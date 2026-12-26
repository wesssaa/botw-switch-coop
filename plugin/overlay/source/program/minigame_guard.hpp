#pragma once

/*
 * Bewaakt de gewone save tijdens een minigame. De regels staan in klaar\v13-minigames-plan.md : eerst opslaan, dan pas beginnen ; tijdens de
 * minigame niets delen en niets in save:/coop schrijven ; erna laadt het spel die opslag weer. Speldraad, Isolated() elke draad.
 */
namespace coop::minigame_guard {

    enum class Step : int {
        Idle,
        Saving,    /* de gewone save wordt vastgelegd */
        Ready,     /* vastgelegd en afgeschermd : de minigame mag beginnen */
        Refused,   /* het spel mocht nu niet opslaan : er is niets veranderd. Leave() maakt er weer Idle van. */
        Restoring, /* de gewone save wordt geladen */
    };

    void Enter();
    void Leave();
    Step Now();
    bool Isolated();   /* waar : niets delen, save:/coop niet beschrijven */
    const char* Reason();  /* Saving : waar we op wachten, leeg als het gewoon loopt ; Refused : waarom het niet kan. Tekst voor de speler. */
    void OnFrame();

}
