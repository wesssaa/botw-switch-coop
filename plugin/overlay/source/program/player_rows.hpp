#pragma once

#include "clock.hpp"
#include "game.hpp"
#include "players.hpp"
#include "session.hpp"

/* Rijen per speler (players.hpp, Rows) met de scene waarin hun spullen gelden. */
namespace coop::players {

    /* Met een partner : zijn bezoek aan deze scene, zoals altijd. Met meer : per speler, dan verandert er niets als de maat wisselt. */
    inline coop::session::SpatialScope RowScope(int row, const coop::game::LoadedStage& stage) {
        if (!Many())
            return coop::session::g_Remote.ScopeInStage(stage);
        const int id = g_Rows.Owner(row);
        float pos[3];
        if (stage.m_Revision == 0 || id == 0 || !PosIn(id, stage.m_Key, coop::clock::NowMs(), pos))
            return {};
        return { stage.m_Revision, 1ull << 62 | static_cast<std::uint64_t>(id) };
    }

    /* Voor wat bij de wereld hoort (vuur, gras, schakelaars, vijanden, pijlen, voorwerpen) : is er nog iemand in deze scene ? Gewoon
       het bezoek van de maat. Is die net ergens anders (schrijn, twee groepjes) en een ander wel hier, dan gaat het met hem door. */
    inline coop::session::SpatialScope WorldScope(const coop::game::LoadedStage& stage) {
        const auto scope = coop::session::g_Remote.ScopeInStage(stage);
        if (scope.m_PeerTrack != 0 || stage.m_Revision == 0 || !Many() || LowestHere(0, stage.m_Key, coop::clock::NowMs()) == 0)
            return scope;
        return { stage.m_Revision, 1ull << 61 };
    }

}
