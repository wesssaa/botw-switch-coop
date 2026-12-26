#include "minigame_glide.hpp"

#include "minigame_glide_rules.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstring>

/* Zie minigame_glide.hpp. */
namespace coop::minigame_glide {

    namespace {
        /*
         * Links acteur, 1.9.0. De actie "zweven" (main+0xc86558) rekent elk beeld de bewegingsvector uit richting de stick, en main+0xcd7dd4
         * geeft hem door aan de bewegingsregelaar : lengte keer 30 is de snelheid, en bij zweven geldt daar geen bovengrens.
         */
        constexpr std::uintptr_t Player_MoveX = 0x181c, Player_MoveZ = 0x1824, Player_StickWay = 0x1c74, Player_Stick = 0x209c;
        constexpr std::uintptr_t Actor_Mtx = 0x398, Actor_Physics = 0x578, Physics_Controller = 0x80;
        /* De snelheid van de regelaar, m/s. Het spel gebruikt ze zelf ook zo bij het dichtklappen van het doek (main+0xc86294) : lezen, de
           hoogte aanpassen, zetten. */
        constexpr std::uintptr_t GetVelocity = 0x12a84a4, SetVelocity = 0x12a85a0;

        Cruise s_Cruise;
        std::uint64_t s_Last = 0, s_NextLog = 0;

        template <class T> T Read(std::uintptr_t at) {
            T v;
            std::memcpy(&v, reinterpret_cast<const void*>(at), sizeof(v));
            return v;
        }
        void Write(std::uintptr_t at, float v) { std::memcpy(reinterpret_cast<void*>(at), &v, sizeof(v)); }
        bool Sane(float v, float most) { return std::isfinite(v) && std::fabs(v) <= most; }
    }

    void Hold(const coop::game::PlayerState& st, std::uint64_t now) {
        const auto actor = st.m_PlayerActor;
        if (actor == 0 || !coop::game::CanReadMemory(actor, Player_Stick + 4))
            return;
        const auto physics = Read<std::uintptr_t>(actor + Actor_Physics);
        if (physics == 0 || !coop::game::CanReadMemory(physics, Physics_Controller + 8))
            return;
        const auto controller = Read<std::uintptr_t>(physics + Physics_Controller);
        if (controller == 0 || !coop::game::CanReadMemory(controller, 0x140))
            return;

        const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
        float speed[3] = {};
        reinterpret_cast<void (*)(std::uintptr_t, float*)>(base + GetVelocity)(controller, speed);

        In in;
        std::memcpy(in.m_Pos, st.m_Pos, sizeof(in.m_Pos));
        in.m_Move[0] = Read<float>(actor + Player_MoveX);
        in.m_Move[1] = Read<float>(actor + Player_MoveZ);
        in.m_Fall = speed[1];
        in.m_Facing = std::atan2(Read<float>(actor + Actor_Mtx + 8), Read<float>(actor + Actor_Mtx + 40));
        in.m_Stick = Read<float>(actor + Player_Stick);
        in.m_Way = static_cast<float>(Read<std::int32_t>(actor + Player_StickWay)) * (3.14159265f / 2147483648.0f);
        in.m_Now = now;
        /* Klopt er iets niet, dan liever gewoon zweven. */
        if (!Sane(in.m_Move[0], 3.0f) || !Sane(in.m_Move[1], 3.0f) || !Sane(in.m_Stick, 2.0f) || !Sane(in.m_Facing, 4.0f) || !Sane(speed[0], 80.0f)
            || !Sane(speed[1], 80.0f) || !Sane(speed[2], 80.0f)) {
            if (now >= s_NextLog)
                Logging.Log("[botw-coop] zweefrace : vreemde waarden, snelheid niet vastgezet");
            s_NextLog = now + 5000;
            return;
        }

        const bool fresh = now - s_Last > GapMs;
        s_Last = now;
        const Out out = s_Cruise.Step(in);
        Write(actor + Player_MoveX, out.m_Move[0]);
        Write(actor + Player_MoveZ, out.m_Move[1]);
        const float to[3] = { speed[0], out.m_Fall, speed[2] };
        reinterpret_cast<void (*)(std::uintptr_t, const float*)>(base + SetVelocity)(controller, to);
        if (fresh || now >= s_NextLog) {
            s_NextLog = now + 5000;
            Logging.Log("[botw-coop] zweefrace : vaste snelheid %s, regelaar %.1f m/s en %.1f omhoog, stick %.2f, bijgesteld x%.2f en %.1f m/s", fresh ? "aan" : "loopt",
                static_cast<double>(std::hypot(speed[0], speed[2])), static_cast<double>(speed[1]), static_cast<double>(in.m_Stick), static_cast<double>(s_Cruise.Gain()),
                static_cast<double>(s_Cruise.Bias()));
        }
    }

}
