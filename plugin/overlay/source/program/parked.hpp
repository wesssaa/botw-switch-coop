#pragma once

#include <cstdint>

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "session.hpp"

/*
 * Wanneer mag iets dat de partner liet staan (motor : vehicle.cpp, paard : horse.cpp) hier te zien zijn ? Een Gate per voorwerp, alleen spelthread.
 */
namespace coop::parked {

    constexpr std::uint64_t LifetimeMs = 3000;      /* zo lang niets gehoord : weg */
    constexpr std::uint64_t SettleFrames = 150;     /* na het laden, zoals de pop */
    constexpr std::uint64_t ReshowFrames = 90;      /* zo lang minstens weg : vaak wissen en maken beschadigde het geheugen (rn9) */
    constexpr float KeepFactor = 1.1f;              /* pas zoveel verder dan partner_range weer weghalen ; ook voor de pop */
    constexpr int GoneFrames = 5;                   /* een mislukte lezing laat niets knipperen */

    enum class World { Out, Loading, Settling, Ready };

    class Gate {
    public:
        /* Elk beeld. Out : het spel heeft alles al gewist, alleen vergeten. Loading : zelf weghalen (zoals remote_actor.cpp). */
        World Check() {
            const bool inGame = coop::game::ReadPlayer(m_Local) && m_Local.m_PlayerActor != 0
                && (m_Local.m_Pos[0] != 0.0f || m_Local.m_Pos[1] != 0.0f || m_Local.m_Pos[2] != 0.0f);
            if (!inGame || !coop::game::IsWorldReady()) {
                m_ReadyFrames = 0;
                m_HiddenAt = 0;
                m_Visible = false;
                return inGame ? World::Loading : World::Out;
            }
            return ++m_ReadyFrames <= SettleFrames ? World::Settling : World::Ready;
        }

        /* Na Check() == Ready. present : de partner meldt het ; riding : hij zit erop, dan staat het onder de pop.
           De scope vervalt vanzelf : andere scene, laden bij een van beiden, BYE of een nieuwe verbinding. */
        bool Visible(bool present, bool riding, const coop::session::SpatialScope& scope, std::uint64_t timeMs, const float mtx[12]) {
            return Near(present && !riding, coop::clock::NowMs() - timeMs <= LifetimeMs
                && scope.Matches(coop::session::g_Remote.ScopeInStage(coop::game::ReadLoadedStage())), mtx);
        }

        /* Alleen het bereik. present : het staat er ; fresh : en de melding geldt nu ook. */
        bool Near(bool present, bool fresh, const float mtx[12]) {
            bool show = false;
            if (present && fresh) {
                /* Te ver weg houdt het spel een acteur niet vast (zie de pop, partner_range). */
                const float dx = mtx[3] - m_Local.m_Pos[0], dy = mtx[7] - m_Local.m_Pos[1], dz = mtx[11] - m_Local.m_Pos[2];
                const float range = static_cast<float>(coop::config::g_PartnerRangeM) * (m_Visible ? KeepFactor : 1.0f);
                show = dx * dx + dy * dy + dz * dz <= range * range
                    && (m_Visible || m_HiddenAt == 0 || m_ReadyFrames - m_HiddenAt >= ReshowFrames);
            }
            if (show)
                m_Gone = 0;
            else if (m_Visible && present && ++m_Gone < GoneFrames)
                show = true;
            if (m_Visible && !show)
                m_HiddenAt = m_ReadyFrames;
            m_Visible = show;
            return show;
        }

        /* Het acteur staat er al om een andere reden (paard onder de ruiter) : straks niet opnieuw laten wachten. */
        void Hold() {
            m_Visible = true;
            m_Gone = 0;
        }

    private:
        coop::game::PlayerState m_Local {};
        std::uint64_t m_ReadyFrames = 0;
        std::uint64_t m_HiddenAt = 0;
        int m_Gone = 0;
        bool m_Visible = false;
    };

}
