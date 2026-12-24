#include "champion_fx.hpp"

#include "clock.hpp"
#include "game.hpp"
#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstddef>
#include <cstring>

namespace coop::champion_fx {

    namespace {
        /* 1.9.0 : Actor ELink (main+0x1100bd0) lit l'utilisateur +0x48 dans
           le composant +0x568. La création ELink (f50e80) ne joue que les particules. */
        constexpr std::uintptr_t CreateEffect = 0xf50e80;
        constexpr std::uintptr_t FadeEffect = 0x56d010;
        /* Actor + sleutel + deel + twee handvatten : roept f50e80 aan voor ELink (+0x48) en SLink (+0x50) ; zo start de AI van
           een pijl zijn spoor en vonk (main+0x92d440, +0x92d5b0). Het geluid stopt apart (main+0x159f9e4). */
        constexpr std::uintptr_t EmitActor = 0x159f00c;
        constexpr std::uintptr_t FadeSound = 0x56cc8c;
        constexpr std::uintptr_t PlacePair = 0x159f8a8; /* zo zet de chemie van het spel haar ontploffing neer (main+0x1181950) */
        constexpr std::uintptr_t PlayerShieldHandle = 0x2360;
        constexpr const char* Names[Count] = { nullptr, "Kago_Wind", "Kago_Lightning" };
        constexpr const char* ShieldNames[] = { nullptr, "Kago_ShieldCount_01", "Kago_ShieldCount_02", "Kago_ShieldCount_03" };
        std::atomic<std::uintptr_t> s_LocalUser { 0 };
        std::atomic<std::uintptr_t> s_LocalShieldHandle { 0 };
        std::atomic<std::uint64_t> s_RemoteShield { 0 };

        struct Running {
            std::atomic<std::uintptr_t> m_Effect { 0 };
            std::atomic<std::uint32_t> m_Id { 0 };
            std::atomic<bool> m_New { false };
        };
        Running s_Running[WatchedCount];

        /* Elk effect van de eigen Link een keer in het log : zo zien we welke er voor de pop nog missen. */
        void NoteLocal(const char* name, const Handle& handle) {
            for (int i = 0; i < WatchedCount; i++)
                if (std::strcmp(name, Watched[i]) == 0) {
                    s_Running[i].m_Id.store(handle.m_Id, std::memory_order_relaxed);
                    s_Running[i].m_Effect.store(handle.m_Effect, std::memory_order_relaxed);
                    s_Running[i].m_New.store(true, std::memory_order_release);
                }
            static std::atomic<std::uint32_t> s_Known[128] = {};
            std::uint32_t h = 2166136261u;
            for (const char* p = name; *p != '\0'; p++)
                h = (h ^ static_cast<std::uint8_t>(*p)) * 16777619u;
            h |= 1u;
            for (auto& known : s_Known) {
                std::uint32_t seen = 0;
                if (known.compare_exchange_strong(seen, h, std::memory_order_relaxed)) {
                    Logging.Log("[botw-coop] lokaal effect : \"%s\"", name);
                    return;
                }
                if (seen == h)
                    return;
            }
        }

        std::uintptr_t s_ShieldUser = 0;
        Handle s_ShieldHandle;
        unsigned s_AppliedCharges = 0;

#ifdef COOP_TEST_KIT
        struct Redirected {
            std::atomic<std::uintptr_t> m_From { 0 }, m_To { 0 };
        };
        Redirected s_Redirected[2]; /* beeld, geluid */
#endif

        HOOK_DEFINE_TRAMPOLINE(CreateEffectHook) {
            static void Callback(std::uintptr_t user, const char* name, Handle* handle) {
#ifdef COOP_TEST_KIT
                for (Redirected& r : s_Redirected)
                    if (user != 0 && user == r.m_From.load(std::memory_order_acquire) && name != nullptr && std::strcmp(name, "Chemical_Explosion") == 0) {
                        user = r.m_To.load(std::memory_order_relaxed);
                        Logging.Log("[botw-coop] test bompijl : ontploffing van de bom omgeleid naar de pijl (%s)", &r == s_Redirected ? "beeld" : "geluid");
                        break;
                    }
#endif
                Orig(user, name, handle);
                if (user == 0 || user != s_LocalUser.load(std::memory_order_relaxed) ||
                    name == nullptr || handle == nullptr || handle->m_Effect == 0)
                    return;
                NoteLocal(name, *handle);
                if (name[0] != 'K')
                    return;
                for (unsigned effect = Wind; effect < Count; effect++) {
                    if (std::strcmp(name, Names[effect]) == 0) {
                        g_Local[effect].store(coop::clock::NowMs(), std::memory_order_relaxed);
                        return;
                    }
                }
                for (unsigned charges = 1; charges <= MaxShieldCharges; charges++) {
                    if (std::strcmp(name, ShieldNames[charges]) == 0) {
                        g_LocalShield.store(charges, std::memory_order_relaxed);
                        return;
                    }
                }
            }
        };

        /* Le joueur relâche la garde : le jeu arrête l'effet dont la poignée est à actor+0x2360 (1.9.0). */
        HOOK_DEFINE_TRAMPOLINE(FadeEffectHook) {
            static Handle* Callback(Handle* handle) {
                if (reinterpret_cast<std::uintptr_t>(handle) == s_LocalShieldHandle.load(std::memory_order_relaxed))
                    g_LocalShield.store(0, std::memory_order_relaxed);
                return Orig(handle);
            }
        };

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
                CreateEffectHook::Orig(user, ShieldNames[charges], &s_ShieldHandle);
                if (s_ShieldHandle.m_Effect != 0)
                    Logging.Log("[botw-coop] Kampioen : schild van Daruk getoond voor de partner (%u)", charges);
            }
        }
    }

    namespace {
        std::uintptr_t ReadUser(std::uintptr_t actor, std::size_t offset) {
            if (actor == 0 || !coop::game::CanReadMemory(actor + 0x568, sizeof(std::uintptr_t)))
                return 0;
            const auto links = *reinterpret_cast<const std::uintptr_t*>(actor + 0x568);
            if (links == 0 || !coop::game::CanReadMemory(links + offset, sizeof(std::uintptr_t)))
                return 0;
            return *reinterpret_cast<const std::uintptr_t*>(links + offset);
        }
    }

    std::uintptr_t EffectUser(std::uintptr_t actor) { return ReadUser(actor, 0x48); }

#ifdef COOP_TEST_KIT
    void RedirectExplosion(std::uintptr_t from, std::uintptr_t to) {
        for (int i = 0; i < 2; i++) {
            const auto target = ReadUser(to, 0x48 + 8 * i);
            s_Redirected[i].m_From.store(0, std::memory_order_release);
            s_Redirected[i].m_To.store(target, std::memory_order_relaxed);
            s_Redirected[i].m_From.store(target != 0 ? ReadUser(from, 0x48 + 8 * i) : 0, std::memory_order_release);
        }
    }
#endif

    bool Alive(const Handle& handle) {
        return handle.m_Effect != 0 && coop::game::CanReadMemory(handle.m_Effect + 0x20, sizeof(std::uint32_t))
            && *reinterpret_cast<const std::uint32_t*>(handle.m_Effect + 0x20) == handle.m_Id;
    }

    bool LocalRuns(int watched) {
        Running& r = s_Running[watched];
        const bool started = r.m_New.exchange(false, std::memory_order_acquire);
        return Alive({ r.m_Effect.load(std::memory_order_relaxed), r.m_Id.load(std::memory_order_relaxed) }) || started;
    }

    void Create(std::uintptr_t user, const char* name, Handle& handle) {
        CreateEffectHook::Orig(user, name, &handle);
    }

    void Fade(Handle& handle) {
        if (Alive(handle))
            FadeEffectHook::Orig(&handle);
        handle = {};
    }

    void Emit(std::uintptr_t actor, const char* name, Part part, Pair& pair) {
        static_assert(sizeof(Pair) == 0x20 && offsetof(Pair, m_Sound) == 0x10);
        if (actor == 0 || !coop::game::CanReadMemory(actor + 0x568, sizeof(std::uintptr_t)))
            return;
        using EmitFn = void (*)(std::uintptr_t actor, const char* name, int part, Pair* pair);
        reinterpret_cast<EmitFn>(exl::util::GetMainModuleInfo().m_Total.m_Start + EmitActor)(actor, name, part, &pair);
    }

    void Place(Pair& pair, const float (&mtx)[12]) {
        using PlaceFn = void (*)(Pair* pair, const float* mtx);
        reinterpret_cast<PlaceFn>(exl::util::GetMainModuleInfo().m_Total.m_Start + PlacePair)(&pair, mtx);
    }

    bool Playing(const Pair& pair) { return Alive(pair.m_Visual) || Alive(pair.m_Sound); }

    void Stop(Pair& pair) {
        Fade(pair.m_Visual);
        if (Alive(pair.m_Sound)) {
            using FadeFn = void (*)(Handle* handle, int frames);
            reinterpret_cast<FadeFn>(exl::util::GetMainModuleInfo().m_Total.m_Start + FadeSound)(&pair.m_Sound, -1);
        }
        pair.m_Sound = {};
    }

    void Install() {
        CreateEffectHook::InstallAtOffset(CreateEffect);
        FadeEffectHook::InstallAtOffset(FadeEffect);
    }

    void SetLocalActor(std::uintptr_t actor) {
        const auto user = EffectUser(actor);
        if (s_LocalUser.exchange(user, std::memory_order_relaxed) != user) {
            g_LocalShield.store(0, std::memory_order_relaxed);
            for (Running& r : s_Running) {
                r.m_Effect.store(0, std::memory_order_relaxed);
                r.m_New.store(false, std::memory_order_relaxed);
            }
        }
        s_LocalShieldHandle.store(user != 0 ? actor + PlayerShieldHandle : 0, std::memory_order_relaxed);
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
                CreateEffectHook::Orig(user, Names[effect], &handle);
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

#ifdef COOP_TEST_CHAMPION_FX
    void DebugEmit(Effect effect) {
        const auto user = s_LocalUser.load(std::memory_order_relaxed);
        if (user != 0) {
            Handle handle;
            CreateEffectHook::Callback(user, Names[effect], &handle);
            Logging.Log("[botw-coop] Kampioen : TESTTOOL %s, gemaakt=%d", Names[effect], handle.m_Effect != 0);
        }
    }
#endif

}
