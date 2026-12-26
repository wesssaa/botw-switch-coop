#pragma once

#include <cstdint>

#include "players.hpp"
#include "seqvalue.hpp"
#include "session.hpp"

/*
 * Zelfgelegde kampvuren gedeeld (nog niet in het spel gezien). Een houtbundel wordt in
 * het spel een acteur FireWoodFromBundle (drop van Obj_FireWoodBundle, ActorInfo) zonder kaartnummer, dus die bestaat
 * alleen bij wie hem neerlegt.
 *
 * - maker : CAMP <plek 0..7> <nummer> <0 weg / 1 ligt er / 2 brandt> <x y z> <scene>, bij een verandering en elke seconde ;
 * - ander : zelfde acteur op die plaats, aangestoken of gedoofd als het bij de maker verandert, weg als het daar opraakt ;
 * - steekt de ander zijn kopie aan (vuursteen, pijl, wapen) of dooft ze daar (regen, water), dan vraagt hij de maker hetzelfde
 *   te doen : CAMX <maker> <plek> <nummer> <1 aan / 0 uit> <scene>. De maker meldt het daarna gewoon met CAMP ;
 * - meldt de maker niets meer (geladen, dood, ver weg, weggevallen), dan wordt de kopie na AdoptFrames ons eigen hout en melden
 *   wij het. Wie terugkomt krijgt het vuur dus weer te zien. Ligt er bij hem nog hout op die plek, dan is dat de kopie ;
 *   melden allebei hetzelfde vuur, dan houdt het laagste spelernummer het ;
 *   Hout dat de maker als laatste uit meldde nemen wij niet over ;
 * - gedoofd hout is eerst een tijd onbrandbaar, anders vat het meteen weer vlam (campfire_rules.hpp) ;
 * - verdwijnt een kopie hier vanzelf, dan komt ze niet terug.
 */
namespace coop::campfire {

    constexpr int Slots = 8;
    constexpr int CopySlots = Slots * coop::players::Max; /* kopieen : rij van de speler (player_rows.hpp) * Slots + vak */

    enum State : std::uint32_t { State_Gone = 0, State_Placed = 1, State_Burning = 2 };

    struct Fire {
        coop::session::SpatialScope m_Scope;
        std::uint32_t m_Serial = 0; /* 0 : niets te melden */
        std::uint32_t m_State = State_Gone;
        float         m_Pos[3] = {};
    };

    /* Vraag aan de maker : zijn vuur aan of uit, omdat de kopie bij de ander zo veranderde. */
    constexpr std::uint64_t AskLifetimeMs = 3000;
    struct Ask {
        coop::session::SpatialScope m_Scope;
        std::uint64_t m_TimeMs = 0;
        std::uint32_t m_Serial = 0;
        int           m_Owner = 0;
        bool          m_Lit = false;
    };
    inline SeqValue<Ask> g_AskOutgoing[CopySlots]; /* spelthread -> netthread */
    inline SeqValue<Ask> g_AskIncoming[CopySlots]; /* netthread -> spelthread */

    inline SeqValue<Fire> g_Local[Slots];  /* spelthread -> netthread */
    inline SeqValue<Fire> g_Remote[CopySlots]; /* netthread -> spelthread */

    /* Spelthread, elk beeld. */
    void OnFrame();

}
