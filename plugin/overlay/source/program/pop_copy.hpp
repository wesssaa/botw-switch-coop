/*
 * De popbestanden nog een keer, voor een derde of vierde speler (pops.hpp). Alleen opgenomen door pop2.cpp en pop3.cpp, met COOP_POP
 * op 2 of 3. Een macro geeft elke naamruimte met de toestand van een pop hier een eigen naam (gear wordt gear_pop2), dus elke
 * variabele in die bestanden, ook een nieuwe, bestaat vanzelf per pop. Wat van iedereen samen is (spel, klok, instellingen) staat
 * boven de macro's en blijft gedeeld. De helft over de eigen Link wordt niet aangeroepen, en de linker laat hem weg.
 */
#include "anim_state.hpp"
#include "champion_fx.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "flags.hpp"
#include "flame_rules.hpp"
#include "game.hpp"
#include "horse_follow.hpp"
#include "leftovers.hpp"
#include "model_calc.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "pops.hpp"
#include "puppet_pose.hpp"
#include "rune_share.hpp"
#include "rune_stream.hpp"
#include "session.hpp"
#include "shock.hpp"
#include "status.hpp"
#include "sword_probe.hpp"
#include "warp_look.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define COOP_POP_JOIN2(a, b) a##_pop##b
#define COOP_POP_JOIN(a, b) COOP_POP_JOIN2(a, b)
#define COOP_POP_NAME(a) COOP_POP_JOIN(a, COOP_POP)

/* Gedeelde naamruimten waarvan een paar dingen toch van een speler zijn : de rest komt uit het origineel. */
namespace coop::COOP_POP_NAME(session) {
    using namespace coop::session;
    inline RemotePlayer g_Remote;
    inline std::atomic<float> g_InterpDelayMs { 0.0f };
}
namespace coop::COOP_POP_NAME(status) {
    using namespace coop::status;
    inline std::atomic<int> g_RemoteLife { -1 };
}
namespace coop::COOP_POP_NAME(anim_state) {
    using namespace coop::anim_state;
    inline std::atomic<std::uint8_t> g_Remote { Ground }, g_RemoteHold { HoldNone }, g_RemoteMelee { HoldNone }, g_RemoteHeld { HoldNone };
    inline std::atomic<std::uint8_t> g_RemoteRing[ActionRing] {};
    inline std::atomic<std::uint32_t> g_RemoteActions { 0 };
    /* Zelfde als in anim_state.hpp, voor deze speler. */
    inline void SetRemoteHold(std::uint8_t hold) {
        g_RemoteHold.store(hold, std::memory_order_relaxed);
        if (hold >= HoldSword && hold <= HoldSpear)
            g_RemoteMelee.store(hold, std::memory_order_relaxed);
        if (hold >= HoldSword && hold <= HoldBow)
            g_RemoteHeld.store(hold, std::memory_order_relaxed);
    }
    inline void ResetRemoteHold() {
        for (auto* held : { &g_RemoteHold, &g_RemoteMelee, &g_RemoteHeld })
            held->store(HoldNone, std::memory_order_relaxed);
    }
    inline void NoteRemoteAction(std::uint8_t code) {
        const auto n = g_RemoteActions.load(std::memory_order_relaxed);
        g_RemoteRing[n % ActionRing].store(code, std::memory_order_relaxed);
        g_RemoteActions.store(n + 1, std::memory_order_release);
    }
}
namespace coop::COOP_POP_NAME(champion_fx) {
    using namespace coop::champion_fx;
    inline std::atomic<std::uint64_t> g_Remote[Count] {};
    void PlayPending(std::uintptr_t puppet);
    void ReceiveShield(unsigned charges);
    void ForgetPuppet();
    void ClearRemote();
}
namespace coop::COOP_POP_NAME(leftovers) {
    using namespace coop::leftovers;
    inline void Tick() {} /* gebeurt al bij de pop van de maat */
}
/* De straal van Magnesis : een per pop (rune_share.cpp, ShowBeam). */
namespace coop::COOP_POP_NAME(weapons) {
    bool PuppetSlate(float out[12]);
}
namespace coop::COOP_POP_NAME(rune_share) {
    using namespace coop::rune_share;
    inline float RemoteHeldRise() { return coop::rune_share::RemoteHeldRise(COOP_POP - 1); }
    inline void OnFramePuppet(const float* puppetMtx) {
        float slate[12];
        const bool shown = coop::COOP_POP_NAME(weapons)::PuppetSlate(slate);
        coop::rune_share::ShowBeam(COOP_POP - 1, coop::COOP_POP_NAME(session)::g_Remote.Id(), puppetMtx, shown ? slate : nullptr);
    }
}
/* Zelfde regels in het logboek, met het nummer van de pop ervoor. */
struct COOP_POP_NAME(PopLog) {
    template <typename... Args>
    void Log(const char* format, Args... args) const {
        constexpr char Tag[] = "[botw-coop] ";
        char text[480];
        std::snprintf(text, sizeof(text), std::strncmp(format, Tag, sizeof(Tag) - 1) == 0 ? format + sizeof(Tag) - 1 : format, args...);
        Logging.Log("[botw-coop] pop %d : %s", COOP_POP, text);
    }
};
inline constexpr COOP_POP_NAME(PopLog) COOP_POP_NAME(PopLogging);

#define Logging COOP_POP_NAME(PopLogging)
#define session COOP_POP_NAME(session)
#define status COOP_POP_NAME(status)
#define anim_state COOP_POP_NAME(anim_state)
#define champion_fx COOP_POP_NAME(champion_fx)
#define leftovers COOP_POP_NAME(leftovers)
#define rune_share COOP_POP_NAME(rune_share)
#define gear COOP_POP_NAME(gear)
#define weapons COOP_POP_NAME(weapons)
#define vehicle COOP_POP_NAME(vehicle)
#define horse COOP_POP_NAME(horse)
#define parked COOP_POP_NAME(parked)
#define puppet_look COOP_POP_NAME(puppet_look)
#define pop_lines COOP_POP_NAME(pop_lines)
#define remote_actor COOP_POP_NAME(remote_actor)

#include "champion_pop.cpp"
#include "puppet_look.cpp"
#include "gear.cpp"
#include "weapons.cpp"
#include "vehicle.cpp"
#include "horse.cpp"
#include "remote_actor.cpp"
#include "pop_lines.cpp"

namespace coop::pops {

    namespace {
        void Frame() {
            coop::remote_actor::OnFrame();
            coop::vehicle::OnFrameParked();
            coop::horse::OnFrameParked();
        }
    }

    const Instance COOP_POP_JOIN(g, COOP_POP) = { coop::pop_lines::ReceiveCopy, coop::pop_lines::Forget, Frame, coop::remote_actor::PuppetPos,
        coop::remote_actor::PredictHitReaction };

}
