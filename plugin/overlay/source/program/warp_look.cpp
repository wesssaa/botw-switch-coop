#include "warp_look.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>

namespace coop::warp_look {

    namespace {
        namespace fx = coop::champion_fx;

        /* 1.9.0. Speler : bewaart de waarde achter zijn slot, zijn eigen berekening zet hem op het lijf en geeft hem door aan wat hij
           draagt (zo doet Demo_PlayerWarpEffectSet het). Andere acteurs : meteen op alle materialen, alleen als hij verandert. */
        constexpr std::uintptr_t SetPlayer = 0xcbffc4;
        constexpr std::uintptr_t SetActor = 0x15270a4;

        void Call(std::uintptr_t function, std::uintptr_t actor, float level) {
            using SetFn = void (*)(std::uintptr_t actor, float level);
            reinterpret_cast<SetFn>(exl::util::GetMainModuleInfo().m_Total.m_Start + function)(actor, level);
        }

        struct Own {
            Fader m_Fader;
            Threads m_Threads, m_Light;
            std::uint64_t m_AskedAt = 0, m_MovedAt = 0, m_LoadAt = 0; /* laatst gevraagd, verplaatst, geen Link te lezen */
            bool m_Moved = false;       /* de sprong of reis is begonnen */
            bool m_Touched = false;     /* op deze acteur staat iets anders dan 0 */
            std::uintptr_t m_Actor = 0;
        };
        Own s_Own;
        std::atomic<bool> s_HealOwn { false };
    }

    void Dissolve(std::uintptr_t actor, float level) {
        if (actor != 0)
            Call(SetActor, actor, level);
    }

    void Threads::Out(std::uintptr_t actor, std::uint64_t now, std::uint64_t ms) {
        Stop();
        fx::Emit(actor, "Demo005_0_warp", fx::Visual, m_Pair);
        m_Until = now + ms + LingerMs;
    }

    void Threads::In(std::uintptr_t actor, std::uint64_t now, bool sound) {
        Stop();
        fx::Emit(actor, "Demo005_1_warp_appear", sound ? fx::Both : fx::Visual, m_Pair);
        m_Until = now + ThreadsMs;
    }

    void Threads::Heal(std::uintptr_t actor, std::uint64_t now, bool sound) {
        if (!coop::config::g_WarpLook)
            return;
        /* Het opstijgende licht van Mipha's Gratie ; het geluid is dat van beter worden door eten, niet haar klok. */
        Stop();
        fx::Pair chime;
        fx::Emit(actor, "Kago_Heal", fx::Visual, m_Pair);
        if (sound)
            fx::Emit(actor, "HotSpringRecovery", fx::Sound, chime);
        m_Pair.m_Sound = chime.m_Sound;
        m_Until = now + HealMs;
        Logging.Log("[botw-coop] redding : genezend licht op %s, gemaakt=%d", sound ? "Link" : "de pop", m_Pair.m_Visual.m_Effect != 0);
    }

    void Threads::Step(std::uint64_t now) {
        if (m_Until != 0 && now >= m_Until)
            Stop();
    }

    void Threads::Stop() {
        fx::Stop(m_Pair);
        m_Until = 0;
    }

    void Pop::Leave(std::uintptr_t actor, std::uint64_t now, std::uint64_t ms) {
        if (!coop::config::g_WarpLook || !m_Fader.Leave(now, ms))
            return;
        m_LandAt = 0;
        m_Vanishing = false;
        m_Threads.Out(actor, now, ms);
        Logging.Log("[botw-coop] teleportbeeld : pop lost op (%lu ms)", ms);
    }

    void Pop::Show(std::uintptr_t actor, std::uint64_t now, bool threads) {
        m_LandAt = 0;
        m_Vanishing = false;
        if (threads)
            m_Threads.In(actor, now, false);
        else
            m_Threads.Stop();
        Logging.Log("[botw-coop] teleportbeeld : pop verschijnt%s", threads ? "" : " zonder lichtdraden");
    }

    void Pop::Landed(std::uint64_t now) {
        if (Out())
            m_LandAt = now + LandMs;
    }

    void Pop::Moved(std::uintptr_t actor, std::uint64_t now, float step) {
        if (!coop::config::g_WarpLook || step < (Out() ? OutJumpM : JumpM))
            return;
        if (Out()) {
            m_Fader.Appear(now, InMs);
        } else {
            m_Fader.AppearNew(now, InMs); /* een oudere mod, of een sprong zonder aankondiging */
        }
        Show(actor, now, true);
    }

    void Pop::New(std::uintptr_t actor, std::uint64_t now) {
        if (!coop::config::g_WarpLook)
            return;
        m_Fader.AppearNew(now, InMs);
        Show(actor, now, true);
    }

    bool Pop::Vanish(std::uintptr_t actor, std::uint64_t now) {
        if (!coop::config::g_WarpLook)
            return false;
        if (!Out())
            Leave(actor, now, OutMs);
        m_Vanishing = true;
        return m_Fader.Now() == Phase::Out;
    }

    void Pop::Back(std::uint64_t now) {
        if (m_Vanishing && m_Fader.Appear(now, InMs))
            Show(0, now, false);
        m_Vanishing = false;
    }

    void Pop::Forget() {
        m_Fader = {};
        m_Threads.Stop();
        m_Light.Stop();
        m_LandAt = 0;
        m_Vanishing = m_Touched = false;
    }

    bool Pop::Step(std::uintptr_t actor, std::uint64_t now, float& level) {
        m_Fader.Step(now);
        m_Threads.Step(now);
        m_Light.Step(now);
        /* Geen sprong op het scherm gezien (hij kwam vlakbij weer neer), of hij bleef te lang weg. */
        if (Out() && ((m_LandAt != 0 && now >= m_LandAt) || m_Fader.GoneTooLong(now))) {
            const bool landed = m_LandAt != 0;
            m_Fader.Appear(now, InMs);
            Show(actor, now, landed);
        }
        const bool busy = m_Fader.Now() != Phase::None;
        level = m_Fader.Level(now);
        if (!busy && !m_Touched)
            return false;
        m_Touched = busy;
        Dissolve(actor, level);
        return true;
    }

    bool Leave(const coop::game::PlayerState& st) {
        if (!coop::config::g_WarpLook)
            return true;
        const std::uint64_t now = coop::clock::NowMs();
        s_Own.m_AskedAt = now;
        if (s_Own.m_Fader.Leave(now, OutMs)) {
            s_Own.m_Moved = false;
            s_Own.m_Threads.Out(st.m_PlayerActor, now, OutMs);
            coop::anim_state::NoteLocalAction(coop::anim_state::ActWarpOut);
            Logging.Log("[botw-coop] teleportbeeld : Link lost op");
        }
        return s_Own.m_Fader.Now() == Phase::Gone;
    }

    void OnFrame(bool ready, const coop::game::PlayerState& st, bool moving, bool more) {
        const std::uint64_t now = coop::clock::NowMs();
        const std::uintptr_t actor = ready ? st.m_PlayerActor : 0;
        if (actor != 0 && s_HealOwn.exchange(false, std::memory_order_relaxed))
            s_Own.m_Light.Heal(actor, now, true);
        if (actor == 0) {
            s_Own.m_LoadAt = now;
            if (moving) {
                s_Own.m_Moved = true;
                s_Own.m_MovedAt = now;
            }
            return; /* na het laden is het een nieuwe Link : hieronder weer zetten */
        }
        if (actor != s_Own.m_Actor) {
            s_Own.m_Actor = actor;
            s_Own.m_Touched = false;
        }
        Fader& fader = s_Own.m_Fader;
        fader.Step(now);
        s_Own.m_Threads.Step(now);
        s_Own.m_Light.Step(now);
        if (fader.Now() == Phase::Out || fader.Now() == Phase::Gone) {
            if (moving) {
                s_Own.m_Moved = true;
                s_Own.m_MovedAt = now;
            }
            const bool arrived = s_Own.m_Moved && !moving && (!more || now - s_Own.m_MovedAt >= NextMs);
            const bool dropped = !s_Own.m_Moved && now - s_Own.m_AskedAt >= AskMs;
            const bool stuck = (fader.GoneTooLong(now) && now - s_Own.m_LoadAt >= GoneMs) || (!moving && coop::cutscene::IsEventActive());
            if (arrived || dropped || stuck) {
                fader.Appear(now, InMs);
                if (arrived)
                    s_Own.m_Threads.In(actor, now, true);
                else
                    s_Own.m_Threads.Stop();
                coop::anim_state::NoteLocalAction(coop::anim_state::ActWarpIn);
                Logging.Log("[botw-coop] teleportbeeld : Link verschijnt (%s)", arrived ? "aangekomen" : dropped ? "ging niet door" : "duurde te lang of filmpje");
            }
        }
        const bool busy = fader.Now() != Phase::None;
        if (busy || s_Own.m_Touched)
            Call(SetPlayer, actor, fader.Level(now));
        s_Own.m_Touched = busy;
    }

    void HealOwn() { s_HealOwn.store(true, std::memory_order_relaxed); }

}
