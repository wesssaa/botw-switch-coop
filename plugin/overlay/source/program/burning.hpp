#pragma once

#include <atomic>
#include <cstdint>

#include "burn_rules.hpp"
#include "grass.hpp"
#include "session.hpp"

/*
 * Brandende dingen van de kaart (nog niet in het spel gezien) : kisten, tonnen, bomen, doornranken, borden, het seinvuur en
 * vijanden. Elk spel rekent zijn eigen vuur uit, dus een kist die hier door een pijl, bom, wapen of ander vuur vlam vatte,
 * stond bij de ander gewoon heel tot hij ineens weg was.
 *
 * - OFIR <HashId> <0 uit / 1 brandt / 2 blauw vuur> <scene>, bij een verandering en elke RepeatFrames zolang het brandt ;
 * - de ander ziet dezelfde vlam op zijn eigen exemplaar. Alleen beeld : geen schade, geen tweede brand, geen dubbele buit.
 *   Wat het vuur aanricht (kapot, omgevallen, leven van een vijand) gaat al via ODEL, TREE en LIFE ;
 * - brandt het hier zelf al, dan geen tweede vlam. Niets meer gehoord : na StaleFrames uit.
 *
 * Niet hier : fakkels, vuurstandaards en houtvuren (torches.cpp), eigen kampvuur (campfire.cpp), gras (grass.cpp).
 */
namespace coop::burning {

    struct Msg {
        coop::session::SpatialScope m_Scope;
        std::uint32_t m_Hash = 0;
        int           m_Fire = 0; /* zoals game::GetActorFire : 0 uit, 1 brandt, 2 blauw */
        std::uint64_t m_Frame = 0;
    };

    inline coop::grass::Queue<Msg, 64> g_Outgoing, g_Incoming; /* spelthread -> netthread en terug */
    inline std::atomic<std::uint64_t> g_GameFrame { 0 };

    /* Spelthread, elk beeld. */
    void OnFrame();

}
