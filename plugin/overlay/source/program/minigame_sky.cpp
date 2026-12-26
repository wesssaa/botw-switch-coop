#include "minigame_sky.hpp"

#include "game.hpp"
#include "minigame.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

namespace coop::minigame_sky {

    namespace {
        using coop::minigame::State;

        /* 15 is een uur. Van 10 tot 17 uur gebruikt het spel steeds dezelfde kleuren. De tijd loopt door (een uur per minuut) en elke
           sprong schudt de wolken even : daarom hooguit een keer voor de start, en in een ronde van zes minuten geen enkele keer. */
        constexpr float Eleven = 165.0f, BeforeStart = 195.0f, Latest = 250.0f;
        constexpr int Clear = 0;

        void Check(const coop::game::WorldState& world, float haze) {
            static int s_Frames = 0;
            static State s_Said = State::Off;
            const State state = coop::minigame::Now();
            if (state != State::Ready && state != State::Playing) {
                s_Said = state == State::Traveling ? State::Off : s_Said;
                s_Frames = 0;
                return;
            }
            if (s_Said == state || ++s_Frames < 90)
                return;
            s_Said = state;
            Logging.Log("[botw-coop] minigame lucht : %d:%02d uur, weer %d (0 is helder), klimaat %d, vocht was %.1f", static_cast<int>(world.m_Time / 15.0f),
                static_cast<int>(world.m_Time * 4.0f) % 60, world.m_Weather, world.m_Climate, static_cast<double>(haze));
        }
    }

    bool On() {
        const State state = coop::minigame::Now();
        return state >= State::Traveling && state <= State::Finished;
    }

    void OnFrame() {
        coop::game::WorldState world;
        if (!On() || !coop::game::IsWorldReady() || !coop::game::ReadWorld(world))
            return;
        const float latest = coop::minigame::Now() <= State::Ready ? BeforeStart : Latest;
        if (world.m_Time < Eleven - 0.1f || world.m_Time > latest) {
            coop::game::RequestWorldTime(Eleven);
            static int s_Logs = 0;
            if (s_Logs++ < 20)
                Logging.Log("[botw-coop] minigame lucht : tijd %.1f naar 11 uur, alleen op dit scherm", static_cast<double>(world.m_Time));
        }
        coop::game::RequestWeather(Clear);
        coop::game::SetSunShower(world, false);
        Check(world, coop::game::ClearHaze(world));
    }

}
