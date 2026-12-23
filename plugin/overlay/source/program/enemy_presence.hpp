#pragma once

#include <cstdint>

#include "flags.hpp"
#include "game.hpp"
#include "spatial_scope.hpp"

/*
 * Kaartvijanden (met HashId) die maar bij een van beide spelers bestaan of wakker zijn.
 *
 * Elk spel laadt en wekt zijn eigen vijanden. Komt er bij de een iets tevoorschijn en bij de ander niet, dan vocht de een
 * voor de ogen van de ander tegen niets. Wie zo'n vijand heeft, meldt hem (bericht EHAS <hash> <naam> <leven> <max> <plek>
 * <scene>) : een keer als hij verschijnt, en daarna elke 2 s zolang de partner er zelf niets over stuurt. De ander maakt
 * dan een kopie met hetzelfde nummer ; plaats, leven, animaties en leiding gaan daarna via enemy_life.cpp, net als bij de
 * nachtvijanden. Komt de echte alsnog, dan gaat de kopie weg.
 *
 * Schrijft ook per vijand in het logboek ("vijandlijst") : hier, bij de partner, wie leidt, en hoeveel later.
 * Niet getest in het spel.
 */
namespace coop::enemy_presence {

    struct Msg {
        std::uint32_t m_Hash = 0;
        char          m_Name[48] = {};
        int           m_Life = 0, m_MaxLife = 0;
        float         m_Pos[3] = {};
        coop::session::SpatialScope m_Scope;
        std::uint64_t m_TimeMs = 0; /* tijd van plaatsen in de wachtrij */
    };
    inline constexpr std::uint64_t MaxAgeMs = 2000;

    inline coop::flags::Queue<Msg, 64> g_Outgoing; /* spelthread -> netwerkthread */
    inline coop::flags::Queue<Msg, 64> g_Incoming; /* netwerkthread -> spelthread */

    /* Spelthread, elk beeld, voor enemy_life::OnFrame. */
    void OnFrame();

    /* Vult het nummer van de echte vijand in als deze acteur (HashId 0) onze kopie is. Spelthread. */
    bool Number(coop::game::ActorInfo& info);

    /* Is deze acteur (HashId 0) onze kopie van een kaartvijand, ook net gemaakt of op weg naar buiten ? Dan is het geen losse
       vijand voor night_enemies.cpp : die zou hem een tweede nummer geven, en de partner kreeg er een naast zijn echte. */
    bool IsCopy(std::uintptr_t actor);

}
