#include "minigame_screen.hpp"

#include "clock.hpp"
#include "game.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>

namespace coop::minigame_screen {

    namespace {
        /* De beheerder van deze schermen ; ze bestaan alleen als hij er is (0 : titelscherm, laden). */
        constexpr std::uintptr_t Manager = 0x1e374b8;
        constexpr std::uintptr_t TimeShow = 0xe7d6e0, TimeSet = 0xe7d750, TimeHide = 0xe7d740;
        constexpr std::uintptr_t StartShow = 0xe7d480, StartDone = 0xe7d530;
        constexpr std::uintptr_t FinishShow = 0xe7dab0, OutcomeShow = 0xe7dae0, OutcomeHide = 0xe7db50;

        /* 1.9.0. Haalt het laadscherm weg (Fade_00, scherm 0x4e van de beheerder) ; het spel roept hem aan als de wereld er staat. */
        constexpr std::uintptr_t LoadingClose = 0xd0ab38;
        std::atomic<bool> s_Hold { false }, s_Held { false };
        std::atomic<std::uint64_t> s_HeldAt { 0 };

        HOOK_DEFINE_TRAMPOLINE(LoadingCloseHook) {
            static void Callback(std::uintptr_t stage) {
                if (!s_Hold.load(std::memory_order_acquire))
                    return Orig(stage);
                if (!s_Held.exchange(true, std::memory_order_acq_rel)) {
                    s_HeldAt.store(coop::clock::NowMs(), std::memory_order_relaxed);
                    Logging.Log("[botw-coop] minigame : laadscherm blijft staan tot de baan er is");
                }
            }
        };

        bool s_Time = false;
        bool s_Outcome = false;

        std::uintptr_t Base() { return exl::util::GetMainModuleInfo().m_Total.m_Start; }

        /* TimeSet en de twee Hide's kijken zelf niet of de beheerder er is. */
        bool Ready() { return coop::game::IsSupported() && coop::game::IsWorldReady() && *reinterpret_cast<const std::uintptr_t*>(Base() + Manager) != 0; }

        bool Ask(std::uintptr_t function, int value) { return (reinterpret_cast<int (*)(int)>(Base() + function)(value) & 1) != 0; }
    }

    void Install() { LoadingCloseHook::InstallAtOffset(LoadingClose); }

    void HoldLoading(bool hold) {
        static bool s_GaveUp = false;
        const std::uint64_t now = coop::clock::NowMs(), at = s_HeldAt.load(std::memory_order_relaxed);
        if (!hold)
            s_GaveUp = false;
        else if (s_Held.load(std::memory_order_acquire) && now - at > HoldLimitMs)
            s_GaveUp = true;
        s_Hold.store(hold && !s_GaveUp, std::memory_order_release);
        /* De beheerder kan er even niet zijn (volgende laadscherm) : dan is er ook niets meer weg te halen. */
        if ((hold && !s_GaveUp) || !s_Held.exchange(false, std::memory_order_acq_rel))
            return;
        const bool there = coop::game::IsSupported() && *reinterpret_cast<const std::uintptr_t*>(Base() + Manager) != 0;
        if (there)
            LoadingCloseHook::Orig(0);
        Logging.Log("[botw-coop] minigame : laadscherm %s na %lu ms%s", there ? "weg" : "was al weg", now - at, s_GaveUp ? ", duurde te lang" : "");
    }

    bool LoadingHeld() { return s_Held.load(std::memory_order_acquire); }

    bool CountDown() { return Ready() && Ask(StartShow, 0); }
    bool Started() { return Ready() && Ask(StartDone, 0); }

    void ShowTime(std::uint32_t ms) {
        if (!Ready())
            return;
        if (!s_Time) {
            s_Time = Ask(TimeShow, 0);
            if (!s_Time)
                return;
            Logging.Log("[botw-coop] minigame : klok van het spel in beeld");
        }
        reinterpret_cast<void (*)(std::int64_t)>(Base() + TimeSet)(ms);
    }

    void HideTime() {
        if (s_Time && Ready())
            reinterpret_cast<void (*)()>(Base() + TimeHide)();
        s_Time = false;
    }

    bool Finish() { return Ready() && Ask(FinishShow, 0); }

    bool Outcome(bool record) {
        if (!Ready() || !Ask(OutcomeShow, record ? 0 : 1))
            return false;
        return s_Outcome = true;
    }

    void HideOutcome() {
        if (s_Outcome && Ready())
            reinterpret_cast<void (*)()>(Base() + OutcomeHide)();
        s_Outcome = false;
    }

    void Forget() { s_Time = s_Outcome = false; }

}
