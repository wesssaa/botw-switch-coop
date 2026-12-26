#pragma once

#include <cstdint>

/*
 * Het moment waarop het spel een acteur doorrekent (plek naar het model, botten). Een aanroep wordt verlegd (main+0x151fc30, 1.9.0),
 * dus het kost geen plek in de reserve voor haken.
 * Nodig voor kleding zonder eigen reeksen (gear.cpp, gear-map CGM2) : direct na het lijf van een pop neemt elk stuk de botten over en
 * wordt het zelf doorgerekend, zoals het spel dat voor Link doet (main+0x588324). Lijf en kleding staan zo altijd in hetzelfde beeld.
 */
namespace coop::model_calc {

    constexpr int Pieces = 3;

    void Install();
    bool Installed();

    /* Meethulp (sword_probe.cpp) : wordt in plaats van run aangeroepen en moet run(actor) zelf doen. */
    using RunFn = void (*)(std::uintptr_t actor);
    inline void (*g_Watch)(std::uintptr_t actor, RunFn run) = nullptr;

    /* ---- Spelthread, begin van het beeld. pop : COOP_POP (1 tot 3) ---- */
    /* Deze stukken volgen dit lijf ; 0 : geen stuk. Elk beeld aanroepen. Een stuk dat afvalt rekent het spel weer zelf door. */
    void Follow(int pop, std::uintptr_t body, const std::uintptr_t (&pieces)[Pieces]);
    /* Vangnet : tekent het spel dit stuk en staan zijn botten bij die van het lijf ? Zo niet, dan blijft de huid eronder zichtbaar. */
    bool Fits(int pop, int slot, std::uintptr_t piece);
    void Stop(int pop);

}
