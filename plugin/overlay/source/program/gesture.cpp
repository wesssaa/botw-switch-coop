#include "gesture.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "host_wait.hpp"
#include "session.hpp"
#include "warp.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cmath>
#include <cstring>

namespace coop::gesture {

    namespace {
        std::atomic<Kind> s_Asked { Kind::None };

        bool Plays(std::uintptr_t player, const char* name) {
            return std::strcmp(coop::anim_state::RunningOn(player), name) == 0;
        }

        /* Waar zodra onze eigen Link het gebaar niet vasthield : dan alleen nog bij de partner. */
        bool s_OnlyPartner = !OwnLink;

        /* Zoals het spel zelf : dezelfde reeks voor de benen (sleuf 0) en het bovenlijf (sleuf 1). */
        void Play(std::uintptr_t player, const char* name) {
            coop::game::PlayActorSequence(player, name, 0);
            coop::game::PlayActorSequence(player, name, 1);
        }

        bool Quiet(std::uintptr_t player) {
            return coop::game::PauseReasons() == 0 && !coop::cutscene::IsEventActive() && !coop::warp::IsBusy() && !coop::host_wait::Waiting()
                && coop::anim_state::Shown() == coop::anim_state::Ground && coop::anim_state::LocalHold() == coop::anim_state::HoldNone
                && Plays(player, "Wait") && std::strcmp(coop::anim_state::RunningOn(player, 1), "Wait") == 0;
        }
    }

    void Request(Kind kind) { s_Asked.store(kind, std::memory_order_relaxed); }

    void OnFrame() {
        static Reunion s_Reunion;
        static Photo s_Photo;
        static Kind s_Kind = Kind::None, s_Playing = Kind::None;
        static std::uint64_t s_Until = 0, s_End = 0, s_StillSince = 0;
        static int s_Frames = 0, s_Logs = 0;
        static std::uintptr_t s_Player = 0;

        const auto now = coop::clock::NowMs();
        coop::game::PlayerState st;
        if (!coop::config::g_Gestures || !coop::game::IsSupported() || !coop::game::IsWorldReady() || !coop::game::ReadPlayer(st)
            || st.m_PlayerActor == 0) {
            s_Asked.store(Kind::None, std::memory_order_relaxed);
            s_Kind = s_Playing = Kind::None;
            s_StillSince = 0;
            coop::anim_state::g_KeepIdleOutUntil.store(0, std::memory_order_relaxed);
            return;
        }

        if (s_Playing != Kind::None) {
            const char* const name = Sequence(s_Playing);
            const bool same = s_Player == st.m_PlayerActor, event = coop::cutscene::IsEventActive();
            const char* const legs = same ? coop::anim_state::RunningOn(s_Player, 0) : "";
            const char* const body = same ? coop::anim_state::RunningOn(s_Player, 1) : "";
            const bool ours[2] = { std::strcmp(legs, name) == 0, std::strcmp(body, name) == 0 };
            const bool both = ours[0] && ours[1];
            s_Frames++;
#ifdef COOP_TEST_KIT
            if (s_Frames <= 10)
                Logging.Log("[botw-coop] gebaar : beeld %d, sleuf 0 \"%s\", sleuf 1 \"%s\", Wait %u keer tegengehouden", s_Frames, legs, body,
                    coop::anim_state::g_IdleKeptOut.load(std::memory_order_relaxed));
#endif
            if (both && !event && now < s_End)
                return;
            /* Eerst "Wait" weer toelaten. Loopt ons gebaar nog, dan zetten we Link zelf terug. */
            coop::anim_state::g_KeepIdleOutUntil.store(0, std::memory_order_relaxed);
            for (int slot = 0; slot < 2 && !event; slot++)
                if (ours[slot])
                    coop::game::PlayActorSequence(s_Player, "Wait", slot);
            const char* const other = ours[0] ? body : legs;
            const bool lost = !both && std::strcmp(other, "Wait") == 0;
            s_OnlyPartner |= lost;
            if (s_Logs++ < 60)
                Logging.Log("[botw-coop] gebaar : %s %s na %d beelden (sleuf 0 \"%s\", sleuf 1 \"%s\", Wait %u keer tegengehouden)", name,
                    both && !event ? "gespeeld" : lost ? "NIET gespeeld, voortaan alleen bij de partner," : "afgebroken", s_Frames, legs, body,
                    coop::anim_state::g_IdleKeptOut.load(std::memory_order_relaxed));
            s_Playing = Kind::None;
            s_StillSince = 0;
        }

        coop::session::Sample prev, last;
        std::uint64_t updates = 0;
        const bool seen = coop::session::g_Remote.Snapshot(prev, last, updates);
        const float dx = last.m_Mtx[3] - st.m_Pos[0], dy = last.m_Mtx[7] - st.m_Pos[1], dz = last.m_Mtx[11] - st.m_Pos[2];
        const float distance = seen ? std::sqrt(dx * dx + dy * dy + dz * dz) : 0.0f;
        if (s_Reunion.Step(now, seen, distance))
            Request(Kind::Hello);
        const auto stance = coop::anim_state::g_Remote.load(std::memory_order_relaxed);
        if (s_Photo.Step(now, seen && distance > 1.0f && distance < PhotoM && stance == coop::anim_state::Scope && LooksAt(last.m_Mtx, st.m_Pos)))
            Request(Kind::Hello);

        if (const Kind asked = s_Asked.exchange(Kind::None, std::memory_order_relaxed); asked != Kind::None) {
            s_Kind = asked;
            s_Until = now + WaitMs(asked);
        }
        if (!Quiet(st.m_PlayerActor)) {
            s_StillSince = 0;
        } else if (s_StillSince == 0) {
            s_StillSince = now | 1;
        }
        if (s_Kind == Kind::None)
            return;
        const bool near = seen && distance < (s_Kind == Kind::Hello ? PhotoM : NearM);
        const bool still = s_StillSince != 0 && now >= s_StillSince + StillMs;
        if (near && !still && now < s_Until)
            return;
        if (near && still && s_OnlyPartner) {
            coop::anim_state::NoteLocalSequence(Sequence(s_Kind));
        } else if (near && still) {
            s_Player = st.m_PlayerActor;
            s_Playing = s_Kind;
            s_End = now + LengthMs(s_Kind);
            s_Frames = 0;
            Play(s_Player, Sequence(s_Kind));
            coop::anim_state::g_IdleKeptOut.store(0, std::memory_order_relaxed);
            coop::anim_state::g_KeepIdleOutUntil.store(s_End + 100, std::memory_order_relaxed);
        }
        if (s_Logs++ < 60)
            Logging.Log("[botw-coop] gebaar : %s %s (partner op %.1f m)", Sequence(s_Kind),
                near && still ? s_OnlyPartner ? "alleen bij de partner" : "begint" : near ? "vervalt, Link is bezig" : "vervalt, partner te ver weg", static_cast<double>(distance));
        s_Kind = Kind::None;
    }

}
