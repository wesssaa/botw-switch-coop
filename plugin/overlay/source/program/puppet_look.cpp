#include "puppet_look.hpp"

#include "champion_fx.hpp"
#include "clock.hpp"
#include "game.hpp"
#include "shock.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cmath>
#include <cstring>

namespace coop::puppet_look {

    namespace {
        static_assert(FxCount == coop::champion_fx::WatchedCount);

        using coop::champion_fx::Handle;
        constexpr int FaceSlot = 1, SkinSlot = 2; /* PauseMenuPlayer.bmodellist */

        /* Een sleuf naast die van het lijf. Een pop die net gemaakt is kan de eerste vraag missen : drie keer nakijken. */
        struct Slot {
            const char* m_Name = nullptr;
            int m_Frames = 0, m_Tries = 0;

            void Play(std::uintptr_t actor, int slot, const char* name) {
                m_Name = name;
                m_Frames = 0;
                coop::game::PlayActorSequence(actor, name, slot);
            }
            void Check(std::uintptr_t actor, int slot, const char* what) {
                if (m_Name == nullptr || ++m_Frames != 20 || m_Tries >= 3)
                    return;
                if (std::strcmp(coop::anim_state::RunningOn(actor, slot), m_Name) == 0) {
                    m_Tries = 3;
                    Logging.Log("[botw-coop] pop : %s loopt (\"%s\")", what, m_Name);
                    return;
                }
                if (++m_Tries == 3)
                    Logging.Log("[botw-coop] pop : %s \"%s\" start niet", what, m_Name);
                else
                    Play(actor, slot, m_Name);
            }
        };

        std::uintptr_t s_Actor = 0;
        std::uint32_t s_Id = 0;
        Slot s_Face, s_Skin;
        const char* s_Before = "";
        const char* s_Trail = nullptr;
        Handle s_TrailHandle;
        std::uint64_t s_TrailMs = 0;
        bool s_WasInWater = false;
        float s_LastY = 0.0f, s_Drop = 0.0f;           /* snelste daling van zojuist, m per 1/30 s */
        std::uint64_t s_YMs = 0, s_DropMs = 0;
        constexpr std::uint64_t DropKeepMs = 400;      /* zijn stand "zwemt" komt soms iets na zijn plek */

        void FollowDrop(std::uintptr_t actor, std::uint64_t now) {
            float at[12];
            coop::game::GetActorMtx(actor, at);
            const float y = at[7];
            const std::uint64_t past = now - s_YMs;
            if (past == 0)
                return;
            /* Een sprong van meer dan 5 m is een teleport, geen val. */
            const float drop = s_YMs == 0 || past > 500 || std::fabs(y - s_LastY) > 5.0f ? 0.0f : (y - s_LastY) * 1000.0f / 30.0f / static_cast<float>(past);
            if (drop < s_Drop || now - s_DropMs > DropKeepMs) {
                s_Drop = drop;
                s_DropMs = now;
            }
            s_LastY = y;
            s_YMs = now;
        }
        std::atomic<std::uint64_t> s_Until[FxCount] = {};
        std::uint64_t s_StartedMs[FxCount] = {};
        Handle s_Running[FxCount];
        std::atomic<unsigned> s_ShockCode { 0 };
        std::atomic<std::uint64_t> s_ShockMs { 0 };
        constexpr std::uint64_t ShockFreshMs = 500; /* was de pop er even niet, dan geen schokgolf achteraf */
        std::atomic<bool> s_Flash { false };

        /* Het logboek maakt van Japanse tekens vraagtekens : de spatten krijgen daar een gewone naam. */
        const char* LogName(const char* key) {
            return std::strcmp(key, SplashFor(-1.0f)) == 0 ? "spat groot"
                : std::strcmp(key, SplashFor(-0.1f)) == 0 ? "spat middel" : key;
        }

        /* Elke sleutel een keer in het log, met of het spel er echt iets voor maakte. */
        void NoteMade(const char* key, bool made) {
            static const char* s_Known[64] = {};
            for (const char*& k : s_Known) {
                if (k == nullptr) {
                    k = key;
                    Logging.Log("[botw-coop] pop : effect \"%s\" %s", LogName(key), made ? "gemaakt" : "NIET gemaakt");
                    return;
                }
                if (std::strcmp(k, key) == 0)
                    return;
            }
        }

        void Start(std::uintptr_t user, const char* key, Handle& handle) {
            handle = {};
            if (user == 0)
                return;
            coop::champion_fx::Create(user, key, handle);
            NoteMade(key, handle.m_Effect != 0);
        }

        /* Houdt een effect aan : sommige stoppen vanzelf en beginnen dan opnieuw, hoogstens elke seconde. */
        void Keep(std::uintptr_t user, const char* key, Handle& handle, std::uint64_t& startedMs, std::uint64_t now) {
            if (now - startedMs < 1000 || coop::champion_fx::Alive(handle))
                return;
            startedMs = now;
            Start(user, key, handle);
        }
    }

    void Receive(int fx, int holdMs) {
        if (fx >= 0 && fx < FxCount)
            s_Until[fx].store(coop::clock::NowMs() + static_cast<std::uint64_t>(holdMs), std::memory_order_relaxed);
    }

    void ReceiveFlash() { s_Flash.store(true, std::memory_order_relaxed); }
    void ReceiveShock(unsigned code) {
        s_ShockMs.store(coop::clock::NowMs(), std::memory_order_relaxed);
        s_ShockCode.store(code, std::memory_order_release);
    }

    void OnFrame(std::uintptr_t actor, std::uint32_t id, const char* sequence, bool played, std::uint8_t state) {
        if (sequence == nullptr)
            return;
        if (actor != s_Actor || id != s_Id) {
            /* Andere pop : zijn effecten zijn met hem weg. */
            s_Actor = actor;
            s_Id = id;
            s_Face = s_Skin = {};
            s_Before = "";
            s_Trail = nullptr;
            s_TrailHandle = {};
            s_WasInWater = InWater(state);
            s_YMs = s_DropMs = 0;
            s_Drop = 0.0f;
            for (int i = 0; i < FxCount; i++) {
                s_Running[i] = {};
                s_StartedMs[i] = 0;
            }
        }
        const std::uint64_t now = coop::clock::NowMs();
        FollowDrop(actor, now);
        const auto user = coop::champion_fx::EffectUser(actor);
        const bool changed = std::strcmp(sequence, s_Before) != 0;
        /* Dezelfde beweging opnieuw is een nieuwe klap of slag ; bevroren blijven is dat niet. */
        const bool begins = changed || (played && std::strcmp(sequence, "Frozen") != 0 && std::strcmp(sequence, "SneakFrozen") != 0);
        s_Before = sequence;

        if (const char* const face = FaceFor(sequence); s_Face.m_Name == nullptr || std::strcmp(face, s_Face.m_Name) != 0 || (played && Once(face)))
            s_Face.Play(actor, FaceSlot, face);
        s_Face.Check(actor, FaceSlot, "gezicht");
        /* De gewone huid hoeft pas gezet te worden als hij blauw was. */
        if (const char* const skin = SkinFor(state); s_Skin.m_Name == nullptr ? state == coop::anim_state::Cold || state == coop::anim_state::Frozen
                                                                              : std::strcmp(skin, s_Skin.m_Name) != 0)
            s_Skin.Play(actor, SkinSlot, skin);
        s_Skin.Check(actor, SkinSlot, "huid");

        if (begins) {
            Handle once;
            if (const char* const key = Find(Puffs, sequence); key != nullptr)
                Start(user, key, once);
            if (const char* const key = Find(Voices, sequence); key != nullptr) {
                coop::champion_fx::Pair pair;
                coop::champion_fx::Emit(actor, key, coop::champion_fx::Sound, pair);
                if (pair.m_Sound.m_Effect != 0)
                    NoteMade(key, true);
            }
        }
        if (const bool water = InWater(state); water != s_WasInWater) {
            Handle once;
            if (const char* const splash = water ? SplashFor(s_Drop) : nullptr; splash != nullptr)
                Start(user, splash, once);
            s_WasInWater = water;
        }

        if (const char* const trail = TrailFor(sequence); trail != s_Trail && (trail == nullptr || s_Trail == nullptr || std::strcmp(trail, s_Trail) != 0)) {
            coop::champion_fx::Fade(s_TrailHandle);
            s_Trail = trail;
            s_TrailMs = 0;
        }
        if (s_Trail != nullptr)
            Keep(user, s_Trail, s_TrailHandle, s_TrailMs, now);

        if (const unsigned code = s_ShockCode.exchange(0, std::memory_order_acquire);
            code != 0 && coop::clock::NowMs() - s_ShockMs.load(std::memory_order_relaxed) < ShockFreshMs) {
            float at[12];
            coop::game::GetActorMtx(actor, at);
            coop::shock::Show(at, code);
        }
        if (s_Flash.exchange(false, std::memory_order_relaxed)) {
            Handle once;
            Start(user, coop::champion_fx::ChargeFlash, once);
        }

        for (int i = 0; i < FxCount; i++) {
            if (now < s_Until[i].load(std::memory_order_relaxed))
                Keep(user, i == Shock ? "ElectricShock" : coop::champion_fx::Watched[i], s_Running[i], s_StartedMs[i], now);
            else if (s_Running[i].m_Effect != 0)
                coop::champion_fx::Fade(s_Running[i]);
        }
    }

}
