#include "shock.hpp"

#include "champion_fx.hpp"
#include "clock.hpp"
#include "game.hpp"
#include "leftovers.hpp"
#include "players.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cstring>

/* Zie shock.hpp. */
namespace coop::shock {

    namespace {
        /* 1.9.0. Wekt de schokgolf die het wapen klaar heeft (handvat ; matrix 3x4, kracht op +48, grootte op +56) ; waar : gelukt.
           Vijanden gaan hier ook langs, met hun eigen EnemyShockWave. */
        constexpr std::uintptr_t WakeShockWave = 0x7b2460;
        /* Zo zet het spel plek en grootte op zijn schokgolf (acteur, matrix, 3 x grootte). */
        constexpr std::uintptr_t PlaceActor = 0x152261c;
        /* Waarde van een gedeelde eigenschap voor beeld en geluid ; 19 : de grootte, waar deze sleutel op kiest. */
        constexpr std::uintptr_t SetProperty = 0x159f244;
        constexpr int ScaleProperty = 19;
        constexpr const char* Key = "PlayerShockWave";
        constexpr const char* Actor = "CoopShock";

        constexpr float OwnRadius = 8.0f;           /* de klap hoort bij het wapen van onze Link */
        constexpr int MaxCopies = 2;                /* de tweede alleen met drie of vier spelers */
        constexpr std::uint64_t ShowMs = 2500;      /* zo lang blijft de kopie op zijn plek voor beeld en geluid */
        constexpr std::uint64_t CreateMs = 40000, RetryMs = 10000;

        int s_Logs = 0;
        bool Log() { return s_Logs < 60 && ++s_Logs != 0; }

        /* ---- onze Link ---- */

        struct Hit {
            std::atomic<float> m_Pos[3] {};
            std::atomic<float> m_Scale { 0.0f };
            std::atomic<bool> m_New { false };
        };
        Hit s_Hit;                                  /* de haak schrijft, OnFrame leest */
        std::atomic<unsigned> s_ToSend { 0 };

        HOOK_DEFINE_TRAMPOLINE(WakeShockWaveHook) {
            static bool Callback(coop::game::ActorHandle* handle, const float* params) {
                bool own = false;
                float pos[3] = {}, scale = 0.0f;
                if (handle != nullptr && params != nullptr) {
                    own = std::strcmp(coop::game::GetActorName(coop::game::GetReadyActor(*handle)), Key) == 0;
                    for (int i = 0; i < 3; i++)
                        pos[i] = params[i * 4 + 3];
                    scale = params[14];
                }
                const bool woken = Orig(handle, params);
                if (own && woken) {
                    for (int i = 0; i < 3; i++)
                        s_Hit.m_Pos[i].store(pos[i], std::memory_order_relaxed);
                    s_Hit.m_Scale.store(scale, std::memory_order_relaxed);
                    s_Hit.m_New.store(true, std::memory_order_release);
                }
                return woken;
            }
        };

        void NoteOwn(const coop::game::PlayerState& st, bool partner) {
            if (!s_Hit.m_New.exchange(false, std::memory_order_acquire))
                return;
            float m[12], d[3];
            coop::game::GetActorMtx(st.m_PlayerActor, m);
            for (int i = 0; i < 3; i++)
                d[i] = s_Hit.m_Pos[i].load(std::memory_order_relaxed) - m[i * 4 + 3];
            const float scale = s_Hit.m_Scale.load(std::memory_order_relaxed);
            const bool near = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < OwnRadius * OwnRadius;
            const float ahead = d[0] * m[2] + d[2] * m[10]; /* z-as : zijn kijkrichting */
            if (Log())
                Logging.Log("[botw-coop] schokgolf van Link : grootte %.2f, %.2f m voor hem, %.2f m hoger%s", static_cast<double>(scale),
                    static_cast<double>(ahead), static_cast<double>(d[1]), near ? "" : " (te ver weg, niet gemeld)");
            if (near && partner && scale > 0.0f)
                s_ToSend.store(CodeFor(scale, ahead), std::memory_order_release);
        }

        /* ---- kopieen voor de pops ---- */

        enum class CopyState : std::uint8_t { None, Requested, Alive };
        struct Copy {
            CopyState m_State = CopyState::None;
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0;
            int m_Missing = 0;
            std::uint64_t m_SinceMs = 0, m_ShownMs = 0; /* m_ShownMs 0 : nog nooit */
            float m_Mtx[12] = {};
            coop::champion_fx::Pair m_Pair;
        };
        Copy s_Copies[MaxCopies];
        coop::game::ActorHandle s_Handles[MaxCopies]; /* vast geheugen : het spel schrijft erin tot de acteur klaar is */
        std::uint64_t s_RetryAt = 0;
        int s_Failures = 0;
        constexpr int MaxRefusals = 5;              /* zo vaak achter elkaar geweigerd : oude mod-bestanden, nooit meer vragen */
        int s_Refusals = 0;

        bool Busy(const Copy& c, std::uint64_t now) { return c.m_ShownMs != 0 && now - c.m_ShownMs < ShowMs; }

        void RemoveCopy(int i) {
            Copy& c = s_Copies[i];
            if (c.m_State == CopyState::Requested)
                coop::game::CancelActorRequest(s_Handles[i]);
            else if (c.m_State == CopyState::Alive) {
                if (coop::leftovers::Check(c.m_Actor, c.m_Id, c.m_Missing, Actor) == coop::leftovers::Seen::Here) {
                    coop::champion_fx::Stop(c.m_Pair);
                    coop::game::DeleteActor(c.m_Actor);
                } else
                    coop::leftovers::Add(c.m_Actor, c.m_Id, Actor);
            }
            c = Copy {};
        }

        /* Aan het laden. Zelf wissen, zoals de pop : deze kopieen staan er altijd, en met een model van ons erbij kan het laden
           blijven hangen (NOTES 5.50). Is hij al weg, dan staat hij niet meer in de lijst en raken we hem niet aan. */
        void Clear() {
            for (int i = 0; i < MaxCopies; i++)
                if (s_Copies[i].m_State != CopyState::None)
                    RemoveCopy(i);
        }

        void UpdateCopy(int i, const float (&player)[3], std::uint64_t now) {
            Copy& c = s_Copies[i];
            if (c.m_State == CopyState::None) {
                if (s_Refusals >= MaxRefusals || now < s_RetryAt)
                    return;
                s_Handles[i] = coop::game::ActorHandle {};
                if (!coop::game::RequestCreateActor(Actor, player, s_Handles[i])) {
                    /* Kan ook even zijn (het spel is nog niet klaar om iets te maken). */
                    s_RetryAt = now + RetryMs;
                    Logging.Log("[botw-coop] schokgolf van de partner : het spel weigert \"%s\" (%d van %d, oude mod-bestanden ?)", Actor,
                        ++s_Refusals, MaxRefusals);
                    return;
                }
                s_Refusals = 0;
                c.m_State = CopyState::Requested;
                c.m_SinceMs = now;
                return;
            }
            if (c.m_State == CopyState::Requested) {
                const int status = coop::game::GetHandleStatus(s_Handles[i]);
                if (const auto actor = status == 2 ? coop::game::ReleaseAndWakeActor(s_Handles[i]) : 0; actor != 0) {
                    coop::leftovers::Forget(actor);
                    c.m_Actor = actor;
                    c.m_State = CopyState::Alive;
                    s_Failures = 0;
                    if (Log())
                        Logging.Log("[botw-coop] schokgolf van de partner : %s %d klaar na %lu ms", Actor, i, now - c.m_SinceMs);
                } else if (const bool failed = s_Handles[i].m_Failed || status == 3 || status == 5; failed || now - c.m_SinceMs > CreateMs) {
                    s_Failures += s_Failures < 6;
                    s_RetryAt = now + RetryMs * static_cast<std::uint64_t>(s_Failures);
                    if (Log())
                        Logging.Log("[botw-coop] schokgolf van de partner : aanmaken %s (status %d)", failed ? "mislukt" : "duurt te lang", status);
                    RemoveCopy(i);
                }
                return;
            }
            const auto seen = coop::leftovers::Check(c.m_Actor, c.m_Id, c.m_Missing, Actor);
            /* Vlak na het opstarten zet het spel nieuwe acteurs soms 25 s niet in zijn lijst (26-12-2026) : hij is er dan wel. Zonder
               geduld maakten we er elke 2,5 s een bij. */
            if (seen == coop::leftovers::Seen::Gone && (c.m_Id != 0 || now - c.m_SinceMs > CreateMs))
                RemoveCopy(i);
            if (seen != coop::leftovers::Seen::Here)
                return;
            /* Het model (een pijl, een acteur zonder model is niet beproefd) mag nooit te zien zijn : verborgen, en in rust ook piepklein. */
            coop::game::HideModel(c.m_Actor);
            if (Busy(c, now)) {
                coop::game::SetActorMtx(c.m_Actor, c.m_Mtx);
                return;
            }
            float m[12] = {};
            for (int k = 0; k < 3; k++) {
                m[k * 5] = 0.001f;
                m[k * 4 + 3] = player[k];
            }
            coop::game::SetActorMtx(c.m_Actor, m);
        }
    }

    void Show(const float (&puppet)[12], unsigned code) {
        if (!IsCode(code))
            return;
        const std::uint64_t now = coop::clock::NowMs();
        Copy* use = nullptr;
        for (Copy& c : s_Copies) /* een vrije, anders die het langst bezig is */
            if (c.m_State == CopyState::Alive && c.m_Missing == 0 && coop::game::IsActorListed(c.m_Actor)
                && (use == nullptr || c.m_ShownMs < use->m_ShownMs))
                use = &c;
        const float scale = ScaleOf(code), ahead = AheadOf(code);
        if (use == nullptr) {
            if (Log())
                Logging.Log("[botw-coop] schokgolf van de partner : nog geen %s klaar, niet getoond", Actor);
            return;
        }
        /* Rechtop voor zijn voeten, met zijn kijkrichting. */
        const float x = puppet[2], z = puppet[10], len = __builtin_sqrtf(x * x + z * z);
        const float fx = len > 0.001f ? x / len : 0.0f, fz = len > 0.001f ? z / len : 1.0f;
        const float m[12] = { fz, 0.0f, fx, puppet[3] + fx * ahead, 0.0f, 1.0f, 0.0f, puppet[7], -fx, 0.0f, fz, puppet[11] + fz * ahead };
        std::memcpy(use->m_Mtx, m, sizeof(m));
        use->m_ShownMs = now;
        const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
        const float scales[3] = { scale, scale, scale };
        coop::game::HideModel(use->m_Actor);
        reinterpret_cast<void (*)(std::uintptr_t, const float*, const float*)>(base + PlaceActor)(use->m_Actor, m, scales);
        /* Voor de start : de sleutel kiest op dit moment welk beeld en geluid erbij horen. */
        reinterpret_cast<void (*)(std::uintptr_t, int, float, bool)>(base + SetProperty)(use->m_Actor, ScaleProperty, scale, false);
        coop::champion_fx::Stop(use->m_Pair);
        use->m_Pair = {};
        coop::champion_fx::Emit(use->m_Actor, Key, coop::champion_fx::Both, use->m_Pair);
        coop::champion_fx::Place(use->m_Pair, m);
        if (Log())
            Logging.Log("[botw-coop] schokgolf van de partner : grootte %.2f, %.0f m voor hem, beeld %d, geluid %d", static_cast<double>(scale),
                static_cast<double>(ahead), use->m_Pair.m_Visual.m_Effect != 0, use->m_Pair.m_Sound.m_Effect != 0);
    }

    unsigned TakeLocal() { return s_ToSend.exchange(0, std::memory_order_acquire); }

    void OnFrame() {
        if (coop::game::ReadLoadedStage().m_Revision == 0) {
            Clear();
            s_Hit.m_New.store(false, std::memory_order_relaxed);
            return;
        }
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
            return;
        const bool many = coop::players::Many(), partner = many || coop::session::g_Remote.IsActive();
        NoteOwn(st, partner);
        const std::uint64_t now = coop::clock::NowMs();
        for (int i = 0; i < MaxCopies; i++)
            if (partner && (i == 0 || many))
                UpdateCopy(i, st.m_Pos, now);
            else if (s_Copies[i].m_State != CopyState::None)
                RemoveCopy(i);
    }

    void Install() { WakeShockWaveHook::InstallAtOffset(WakeShockWave); }

}
