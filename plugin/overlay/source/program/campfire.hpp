#pragma once

#include <cstdint>

#include "seqvalue.hpp"
#include "session.hpp"

/*
 * Zelfgelegde kampvuren gedeeld (fires_placed=1 ; standaard uit, nog niet in het spel gezien). Een houtbundel wordt in
 * het spel een acteur FireWoodFromBundle (drop van Obj_FireWoodBundle, ActorInfo) zonder kaartnummer, dus die bestaat
 * alleen bij wie hem neerlegt.
 *
 * - maker : CAMP <plek 0..7> <nummer> <0 weg / 1 ligt er / 2 brandt> <x y z> <scene>, bij een verandering en elke seconde ;
 * - ander : zelfde acteur op die plaats, aangestoken of gedoofd als het bij de maker verandert, weg als het daar opraakt ;
 * - een kopie wordt nooit gemeld. Dooft of verdwijnt ze hier vanzelf, dan komt ze niet terug ;
 * - loopt de maker weg of valt hij uit, dan blijft de kopie van deze speler liggen : het spel ruimt haar zelf op.
 */
namespace coop::campfire {

    constexpr int Slots = 8;

    enum State : std::uint32_t { State_Gone = 0, State_Placed = 1, State_Burning = 2 };

    struct Fire {
        coop::session::SpatialScope m_Scope;
        std::uint32_t m_Serial = 0; /* 0 : niets te melden */
        std::uint32_t m_State = State_Gone;
        float         m_Pos[3] = {};
    };

    inline SeqValue<Fire> g_Local[Slots];  /* spelthread -> netthread */
    inline SeqValue<Fire> g_Remote[Slots]; /* netthread -> spelthread */

    /* Spelthread, elk beeld. */
    void OnFrame();

}
