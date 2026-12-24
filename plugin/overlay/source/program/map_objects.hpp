#pragma once

#include <cstdint>

/*
 * Kaartobjecten waar nog geen acteur bij hoort. Verder weg dan zo'n 45 m tekent het spel van een boom alleen het beeld ; de
 * acteurslijst kent hem dan niet. Alles hier gebeurt op de plaatsingsdraad van het spel zelf (main+0x153caa4), voor zijn eigen
 * werk : zolang zijn bericht nog open staat (+0x16c) wacht het spel met opruimen (main+0x153d808). Erna niet meer : dan kan een
 * andere draad de kaartobjecten bij laden of een schrijn onder ons vandaan halen.
 */
namespace coop::map_objects {

    enum class Result {
        Spawned,  /* het spel maakt de acteur nu */
        Hidden,   /* beeld en botsing weg, zoals het spel het zelf doet (main+0x1492760) */
        Busy,     /* er is al een acteur, of die is in de maak */
        NotFound, /* niet geladen, of niet getekend */
    };

    struct Answer {
        std::uint32_t m_Hash = 0;
        Result        m_Result = Result::NotFound;
        float         m_Pos[3] = {};
    };

    /* Binnen spawnRadius (m, van pos) de acteur laten maken ; verder weg, of als het spel dat weigert : weghalen.
       spawnRadius 0 : altijd weghalen. false : te veel tegelijk. Speldraad. */
    bool Ask(std::uint32_t hash, const float pos[3], float spawnRadius);
    /* Een antwoord ophalen. Speldraad. */
    bool Take(Answer& out);
    /*
     * Alles uit deze lijst dat getekend staat en geen acteur heeft stil weghalen, verspreid over beelden. hashes : oplopend.
     * false : de vorige ronde loopt nog, of te veel. Speldraad.
     */
    constexpr int MaxSweep = 2048;
    bool StartSweep(const std::uint32_t* hashes, int count);
    /* Een weggehaald object ophalen. Speldraad. */
    bool TakeSwept(Answer& out);

    /* Laden : vragen en antwoorden vergeten. Speldraad. */
    void Cancel();

    void Install();

}
