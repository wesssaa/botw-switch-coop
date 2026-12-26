#include "champion_fx.hpp"

#include "clock.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

/* De krachten van de Kampioenen op de pop. Los van de hooks in champion_fx.cpp : elke pop heeft zijn eigen toestand (pop_copy.hpp). */
namespace coop::champion_fx {

    namespace {
        std::atomic<std::uint64_t> s_RemoteShield { 0 };
        std::uintptr_t s_ShieldUser = 0;
        Handle s_ShieldHandle;
        unsigned s_AppliedCharges = 0;

        void UpdateShield(std::uintptr_t user) {
            if (user != s_ShieldUser) {
                ForgetPuppet();
                s_ShieldUser = user;
            }
            const auto message = s_RemoteShield.load(std::memory_order_relaxed);
            const auto age = coop::clock::NowMs() - (message >> 2);
            const unsigned charges = age <= MaxAgeMs ? message & MaxShieldCharges : 0;
            if (charges == s_AppliedCharges)
                return;
            if (Alive(s_ShieldHandle)) {
                Fade(s_ShieldHandle);
                Logging.Log("[botw-coop] Kampioen : schild van Daruk weggehaald voor de partner");
            }
            s_ShieldHandle = {};
            s_AppliedCharges = charges;
            if (charges != 0 && user != 0) {
                Create(user, ShieldNames[charges], s_ShieldHandle);
                if (s_ShieldHandle.m_Effect != 0)
                    Logging.Log("[botw-coop] Kampioen : schild van Daruk getoond voor de partner (%u)", charges);
            }
        }
    }

    void PlayPending(std::uintptr_t puppet) {
        const auto user = EffectUser(puppet);
        UpdateShield(user);
        for (unsigned effect = Wind; effect < Count; effect++) {
            const auto received = g_Remote[effect].exchange(0, std::memory_order_relaxed);
            if (received == 0 || coop::clock::NowMs() - received > MaxAgeMs)
                continue;
            if (user != 0) {
                Handle handle;
                Create(user, Names[effect], handle);
                if (handle.m_Effect != 0)
                    Logging.Log("[botw-coop] Kampioen : %s getoond voor de partner", Names[effect]);
            }
        }
    }

    void ReceiveShield(unsigned charges) {
        s_RemoteShield.store((coop::clock::NowMs() << 2) | charges, std::memory_order_relaxed);
    }

    void ForgetPuppet() {
        s_ShieldUser = 0;
        s_ShieldHandle = {};
        s_AppliedCharges = 0;
    }

    void ClearRemote() {
        s_RemoteShield.store(0, std::memory_order_relaxed);
        for (auto& effect : g_Remote)
            effect.store(0, std::memory_order_relaxed);
    }

}
