#include "ice.hpp"

#include "config.hpp"
#include "game.hpp"
#include "leftovers.hpp"
#include "log_budget.hpp"
#include "player_rows.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstring>

/* Voir ice.hpp. */
namespace coop::ice {

    namespace {
        constexpr const char*   BlockActor = "Obj_IceMakerBlock";
        constexpr int           ScanEvery = 3;
        constexpr float         OwnRadius = 100.0f;    /* nos piliers : a moins de 100 m de nous */
        constexpr float         ShowRadius = 200.0f;   /* pilier du partenaire recree a moins de 200 m de nous */
        constexpr std::uint64_t StaleFrames = 90;      /* ~3 s sans message ICE : pilier tenu pour parti */
        constexpr std::uint64_t PlaceEvery = 30;       /* copie remise a sa place toutes les 30 images */
        constexpr std::uint64_t RequestTimeout = 600; /* images avant d'abandonner une creation (comme bombs.cpp) */

        // BOTW 1.9.0. IceMakerMgr reçoit les deux mots de l'identité de processus.
        constexpr std::uintptr_t IceMakerMgr = 0x1e0cd10;
        constexpr std::uintptr_t BreakBlock = 0xb2e03c;
        constexpr std::uintptr_t ActorProcId = 0x5f0;
        std::atomic<std::uint64_t> s_WatchedIds[CopySlots] {};
        std::atomic<std::uint64_t> s_BrokenIds[CopySlots] {};

        HOOK_DEFINE_TRAMPOLINE(BreakBlockHook) {
            static void Callback(std::uintptr_t manager, const std::uint32_t* id, bool isIceBlock) {
                if (id != nullptr) {
                    std::uint64_t key;
                    std::memcpy(&key, id, sizeof(key));
#ifdef COOP_TEST_RUTA
                    static std::atomic<unsigned> samples {0};
                    if (samples.fetch_add(1, std::memory_order_relaxed) < 12)
                        Logging.Log("[botw-coop] ijs : native breuk %lx type=%d kopieen=%lx,%lx,%lx",
                            key, static_cast<int>(isIceBlock), s_WatchedIds[0].load(), s_WatchedIds[1].load(),
                            s_WatchedIds[2].load());
#endif
                    for (int s = 0; s < CopySlots; s++) {
                        if (key != 0 && key == s_WatchedIds[s].load(std::memory_order_acquire))
                            s_BrokenIds[s].store(key, std::memory_order_release);
                    }
                }
                Orig(manager, id, isIceBlock);
            }
        };

        bool ReadProcId(std::uintptr_t actor, std::uint32_t (&id)[2]) {
            if (actor == 0 || !coop::game::CanReadMemory(actor + ActorProcId, sizeof(std::uintptr_t)))
                return false;
            const auto ptr = *reinterpret_cast<const std::uintptr_t*>(actor + ActorProcId);
            if (!coop::game::CanReadMemory(ptr, sizeof(id)))
                return false;
            std::memcpy(id, reinterpret_cast<const void*>(ptr), sizeof(id));
            // Un acteur dynamique peut avoir un premier mot à -1. Le second
            // distingue ses instances (vu lors de Shatter sur une copie de Ruta).
            return id[1] != 0 && (id[0] != UINT32_MAX || id[1] != UINT32_MAX);
        }

        /* Identite de messagerie de l'acteur, telle que le jeu la passe a BreakBlock (main+0x1070e58 rend
           *(acteur+0x5f0), appelants natifs main+0xb2eadc et 0xb2ed5c). BreakBlock la transmet a la messagerie
           (main+0x140409c), qui lit la structure entiere, pas seulement ses deux premiers mots. Une copie de 8 octets
           sur notre pile lui faisait lire nos variables locales comme des pointeurs : lecture Unmapped Read64 en
           0x3F80000000000000 chez le proprietaire (NOTES, branche feature/multiplayer-4, 2026-12-10). */
        constexpr std::size_t MesTransceiverIdSize = 0x18;
        const std::uint32_t* ProcIdOf(std::uintptr_t actor) {
            std::uint32_t id[2];
            if (!ReadProcId(actor, id))
                return nullptr;
            const auto ptr = *reinterpret_cast<const std::uintptr_t*>(actor + ActorProcId);
            if (!coop::game::CanReadMemory(ptr, MesTransceiverIdSize))
                return nullptr;
            const auto* live = reinterpret_cast<const std::uint32_t*>(ptr);
            /* Relue apres la verification : l'acteur n'a pas change d'identite entre-temps. */
            return live[0] == id[0] && live[1] == id[1] ? live : nullptr;
        }

        /* Nos piliers, par emplacement. */
        std::uintptr_t s_Own[Slots] = {};
        std::uint32_t  s_OwnSerial[Slots] = {};
        std::uint32_t  s_NextSerial = 1;
        std::uint32_t  s_ShatteredSerial[Slots] = {};
        std::uint64_t  s_OwnBreakAt[Slots] = {};

        /* Copies des piliers du partenaire. Poignees en memoire statique (le jeu y ecrit jusqu'a ce que l'acteur soit
           pret, game.hpp). */
        enum class CopyState { None, Requested, Alive, Dead };
        struct Copy {
            coop::session::SpatialScope m_Scope;
            std::uint32_t  m_Serial = 0;
            CopyState      m_State = CopyState::None;
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;       /* leftovers.hpp */
            int            m_Missing = 0;
            std::uint64_t  m_Since = 0;
            std::uint64_t  m_Placed = 0;
            std::uint64_t  m_BreakAt = 0;
        };
        Copy s_Copies[CopySlots];
        coop::game::ActorHandle s_Handles[CopySlots];
        State         s_LastRemote[CopySlots];
        std::uint32_t s_RemoteCount[CopySlots] = {};
        std::uint64_t s_RemoteChanged[CopySlots] = {};

        /* Copies retirees, encore listees quelques images : jamais prises pour nos piliers (meme piege que les bombes).
           Effacees des qu'elles quittent la liste (PruneDying, relecture Codex : sinon un vrai pilier cree plus tard a la
           meme adresse n'etait jamais annonce). */
        std::uintptr_t s_Dying[16] = {};
        int s_NextDying = 0;

        void PruneDying() {
            for (std::uintptr_t& d : s_Dying)
                if (d != 0 && !coop::game::IsActorListed(d))
                    d = 0;
        }

        std::uint64_t s_Frames = 0;
        float s_PlayerPos[3] = {};
        coop::log_budget::Budget s_Logs { 60 };

        bool Log() { return s_Logs.Allow(); }

        void BreakOwned(int s, int row, const coop::session::SpatialScope& scope, std::uint64_t now) {
            Shatter request;
            if (!g_ShatterIncoming[row * Slots + s].TryLoad(request) || !request.m_Scope.Matches(scope)
                || now - request.m_TimeMs > ShatterLifetimeMs || request.m_Serial == 0
                || request.m_Serial != s_OwnSerial[s]
                || s_Own[s] == 0 || !coop::game::IsActorListed(s_Own[s]))
                return;
            if (request.m_Serial == s_ShatteredSerial[s]) {
                // Le message natif peut libérer l'emplacement sans retirer l'acteur.
                // Attendre que le jeu ait eu le temps de le retirer avant de demander sa suppression.
                if (s_OwnBreakAt[s] != 0 && now - s_OwnBreakAt[s] >= 250 && coop::game::DeleteActor(s_Own[s]))
                    s_OwnBreakAt[s] = 0;
                return;
            }
            const std::uint32_t* id = ProcIdOf(s_Own[s]);
            if (id == nullptr)
                return;
            const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
            const auto manager = *reinterpret_cast<const std::uintptr_t*>(base + IceMakerMgr);
            if (!coop::game::CanReadMemory(manager, 0x98))
                return;
            s_ShatteredSerial[s] = request.m_Serial;
            s_OwnBreakAt[s] = now;
            // Le chemin natif libère également l'emplacement dans IceMakerMgr.
            BreakBlockHook::Orig(manager, id, true);
            if (Log())
                Logging.Log("[botw-coop] ijs : breukverzoek ontvangen voor onze pilaar nr.%u", request.m_Serial);
        }

        float Dist2(const float a[3], const float b[3]) {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return dx * dx + dy * dy + dz * dz;
        }

        bool IsCopy(std::uintptr_t actor) {
            if (coop::leftovers::Has(actor))
                return true;
            for (const std::uintptr_t d : s_Dying)
                if (d != 0 && d == actor)
                    return true;
            for (const Copy& c : s_Copies)
                if (c.m_Actor != 0 && c.m_Actor == actor)
                    return true;
            return false;
        }

        bool AnyRequested() {
            for (const Copy& c : s_Copies)
                if (c.m_State == CopyState::Requested)
                    return true;
            return false;
        }

        struct ScanResult {
            std::uintptr_t m_Actor[8] = {};
            int            m_Count = 0;
        };

        bool ScanOne(const coop::game::ActorInfo& info, void* user) {
            if (info.m_Name == nullptr || info.m_HashId != 0 || std::strcmp(info.m_Name, BlockActor) != 0)
                return false;
            if (IsCopy(info.m_Actor) || Dist2(info.m_Pos, s_PlayerPos) > OwnRadius * OwnRadius)
                return false;
            /* Cryonis précharge des piliers en sommeil à l'origine. Le vrai pilier est annoncé
               quand son acteur passe à l'état actif (BaseProc::State::Calc). */
            if (coop::game::GetActorState(info.m_Actor) != 1)
                return false;
            auto* r = static_cast<ScanResult*>(user);
            bool known = false;
            for (const std::uintptr_t a : s_Own)
                known |= a == info.m_Actor;
            /* Copie en creation : un pilier nouveau peut etre elle, pas encore rendue par sa poignee (comme les bombes). */
            if (!known && AnyRequested())
                return false;
            if (r->m_Count < 8)
                r->m_Actor[r->m_Count++] = info.m_Actor;
            return false;
        }

        void ScanLocal(std::uint64_t stageRevision) {
            ScanResult r;
            coop::game::ForEachNamedActor([](const char* name) { return std::strcmp(name, BlockActor) == 0; }, ScanOne, &r);
            /* Piliers disparus : emplacement libre. */
            for (int s = 0; s < Slots; s++) {
                bool still = false;
                for (int i = 0; i < r.m_Count; i++)
                    still |= r.m_Actor[i] == s_Own[s];
                if (s_Own[s] != 0 && !still) {
                    if (Log())
                        Logging.Log("[botw-coop] ijs : onze pilaar nr.%u is verdwenen", s_OwnSerial[s]);
                    s_Own[s] = 0;
                }
            }
            /* Piliers nouveaux : premier emplacement libre, nouveau numero. */
            for (int i = 0; i < r.m_Count; i++) {
                bool known = false;
                for (const std::uintptr_t a : s_Own)
                    known |= a == r.m_Actor[i];
                if (known)
                    continue;
                for (int s = 0; s < Slots; s++)
                    if (s_Own[s] == 0) {
                        s_Own[s] = r.m_Actor[i];
                        s_OwnSerial[s] = s_NextSerial++;
                        if (Log())
                            Logging.Log("[botw-coop] ijs : onze pilaar nr.%u (plek %d)", s_OwnSerial[s], s);
                        break;
                    }
            }
            for (int s = 0; s < Slots; s++) {
                State st;
                st.m_Scope.m_StageRevision = stageRevision;
                st.m_Serial = s_OwnSerial[s];
                st.m_Alive = s_Own[s] != 0 ? 1u : 0u;
                if (s_Own[s] != 0)
                    coop::game::GetActorMtx(s_Own[s], st.m_Mtx);
                g_Local[s].Store(st);
            }
        }

        void RemoveCopy(int s, const char* why) {
            Copy& c = s_Copies[s];
            s_WatchedIds[s].store(0, std::memory_order_release);
            if (c.m_BreakAt != 0)
                g_ShatterOutgoing[s].Store({});
            const auto seen = c.m_Actor != 0 ? coop::leftovers::Check(c.m_Actor, c.m_Id, c.m_Missing, BlockActor) : coop::leftovers::Seen::Gone;
            if (seen == coop::leftovers::Seen::Here) {
                coop::game::DeleteActor(c.m_Actor);
                s_Dying[s_NextDying] = c.m_Actor;
                s_NextDying = (s_NextDying + 1) % 16;
            } else
                coop::leftovers::Add(c.m_Actor, c.m_Id, BlockActor);
            if (c.m_State != CopyState::None && Log())
                Logging.Log("[botw-coop] ijs : pilaar nr.%u van de partner verwijderd (%s)", c.m_Serial, why);
            if (c.m_State == CopyState::Requested)
                coop::game::CancelActorRequest(s_Handles[s]);
            c = Copy {};
        }

        void ApplyRemote(int s, const coop::session::SpatialScope& peerStage) {
            Copy& c = s_Copies[s];
            State want = s_LastRemote[s];
            if (State fresh; g_Remote[s].TryLoad(fresh))
                want = s_LastRemote[s] = fresh;
            const std::uint32_t count = g_Remote[s].Count();
            if (count != s_RemoteCount[s]) {
                s_RemoteCount[s] = count;
                s_RemoteChanged[s] = s_Frames;
            }
            const bool wrongStage = !want.m_Scope.Matches(peerStage);
            const bool stale = wrongStage || s_RemoteChanged[s] == 0 || s_Frames - s_RemoteChanged[s] > StaleFrames;
            if ((c.m_State == CopyState::Requested || c.m_State == CopyState::Alive) && !c.m_Scope.Matches(peerStage))
                RemoveCopy(s, "visite terminee");
            const float at[3] = { want.m_Mtx[3], want.m_Mtx[7], want.m_Mtx[11] };
            const bool wanted = !stale && want.m_Alive != 0 && want.m_Serial != 0 && Dist2(at, s_PlayerPos) <= ShowRadius * ShowRadius;

            if (c.m_State == CopyState::Requested) {
                const int status = coop::game::GetHandleStatus(s_Handles[s]);
                if (status == 2) {
                    if (!wanted || c.m_Serial != want.m_Serial) {
                        coop::game::CancelActorRequest(s_Handles[s]);
                        c = Copy {};
                        return;
                    }
                    c.m_Actor = coop::game::ReleaseAndWakeIceBlock(s_Handles[s], want.m_Mtx);
                    c.m_State = c.m_Actor != 0 ? CopyState::Alive : CopyState::None;
                    c.m_Id = 0;
                    c.m_Missing = 0;
                    coop::leftovers::Forget(c.m_Actor);
                    c.m_Placed = s_Frames;
                    if (c.m_State == CopyState::Alive && Log())
                        Logging.Log("[botw-coop] ijs : pilaar nr.%u van de partner GEMAAKT na %lu frames", c.m_Serial, s_Frames - c.m_Since);
                    if (c.m_State == CopyState::None)
                        coop::game::CancelActorRequest(s_Handles[s]);
                    return;
                } else if (s_Handles[s].m_Failed || status == 3 || status == 5 || s_Frames - c.m_Since > RequestTimeout) {
                    /* Aanvraag intrekken (anders kan er later nog een losse pilaar verschijnen) ; de plek komt vrij bij
                       het laden of bij een nieuw nummer van de partner. */
                    coop::game::CancelActorRequest(s_Handles[s]);
                    c.m_State = CopyState::Dead;
                    if (Log())
                        Logging.Log("[botw-coop] ijs : aanmaken van de pilaar mislukt (status %d), plek %d wacht op een nieuwe pilaar", status, s);
                    return;
                } else {
                    return;
                }
            }
            if (c.m_State == CopyState::Dead) {
                if (want.m_Serial == c.m_Serial)
                    return;
                c = Copy {};
            }
            if (!wanted) {
                if (c.m_State != CopyState::None)
                    RemoveCopy(s, stale ? "niets meer gehoord" : "verdwenen bij de partner");
                return;
            }
            if (c.m_State == CopyState::Alive && c.m_Serial != want.m_Serial)
                RemoveCopy(s, "nouveau pilier");
            if (c.m_State == CopyState::Alive) {
                const auto now = coop::clock::NowMs();
                const auto shatter = s_BrokenIds[s].exchange(0, std::memory_order_acq_rel);
                if (shatter != 0 && shatter == s_WatchedIds[s].load(std::memory_order_acquire) && c.m_BreakAt == 0) {
                    c.m_BreakAt = now;
                    g_ShatterOutgoing[s].Store({peerStage, now, c.m_Serial, coop::players::g_Rows.Owner(s / Slots)});
                    if (Log())
                        Logging.Log("[botw-coop] ijs : verzoek om pilaar nr.%u van de partner te breken", c.m_Serial);
                }
                if (c.m_BreakAt != 0 && now - c.m_BreakAt <= ShatterLifetimeMs)
                    return;
                if (c.m_BreakAt != 0) {
                    c.m_BreakAt = 0;
                    g_ShatterOutgoing[s].Store({});
                }
            }
            const auto seen = c.m_State == CopyState::Alive ? coop::leftovers::Check(c.m_Actor, c.m_Id, c.m_Missing, BlockActor) : coop::leftovers::Seen::Here;
            if (seen == coop::leftovers::Seen::Wait)
                return;      /* het relevé ziet het ontwaken soms pas later */
            if (seen == coop::leftovers::Seen::Gone) {
#ifdef COOP_TEST_RUTA
                if (Log())
                    Logging.Log("[botw-coop] ijs : pilaar nr.%u afwezig na %lu frames", c.m_Serial, s_Frames - c.m_Since);
#endif
                coop::leftovers::Add(c.m_Actor, c.m_Id, BlockActor);
                s_WatchedIds[s].store(0, std::memory_order_release);
                c = Copy {}; /* acteur sorti du relevé : le partenaire peut encore avoir son pilier */
                return;
            }
            if (c.m_State == CopyState::None) {
                s_Handles[s] = coop::game::ActorHandle {};
                if (coop::game::RequestCreateActor(BlockActor, at, s_Handles[s])) {
                    c.m_Scope = peerStage;
                    c.m_State = CopyState::Requested;
                    c.m_Serial = want.m_Serial;
                    c.m_Since = s_Frames;
                    if (Log())
                        Logging.Log("[botw-coop] ijs : pilaar nr.%u van de partner gevraagd op (%.1f, %.1f, %.1f)", want.m_Serial,
                            static_cast<double>(at[0]), static_cast<double>(at[1]), static_cast<double>(at[2]));
                }
                return;
            }
            if (c.m_State == CopyState::Alive && s_WatchedIds[s].load(std::memory_order_relaxed) == 0) {
                std::uint32_t id[2];
                if (ReadProcId(c.m_Actor, id))
                    s_WatchedIds[s].store(static_cast<std::uint64_t>(id[1]) << 32 | id[0], std::memory_order_release);
            }
            /* Copie en place : posee a la matrice du partenaire, a la creation puis de temps en temps. */
            if (c.m_State == CopyState::Alive && (c.m_Placed == 0 || s_Frames - c.m_Placed >= PlaceEvery)) {
                if (coop::game::SetActorBodyTransform(c.m_Actor, want.m_Mtx) != 0)
                    coop::game::SetActorMtx(c.m_Actor, want.m_Mtx);
                c.m_Placed = s_Frames;
            }
        }
    }

    void Install() {
        BreakBlockHook::InstallAtOffset(BreakBlock);
    }

    void OnFrame() {
        s_Frames++;
        const auto stage = coop::game::ReadLoadedStage();
        if (stage.m_Revision == 0) {
            /* Chargement : les acteurs disparaissent avec le monde ; une creation en cours finit apres. */
            for (int s = 0; s < Slots; s++) {
                s_Own[s] = 0;
                State st;
                st.m_Serial = s_OwnSerial[s];
                g_Local[s].Store(st);
            }
            for (int s = 0; s < CopySlots; s++) {
                s_WatchedIds[s].store(0, std::memory_order_release);
                s_BrokenIds[s].store(0, std::memory_order_release);
                g_ShatterOutgoing[s].Store({});
                if (s_Copies[s].m_State == CopyState::Alive || s_Copies[s].m_State == CopyState::Dead)
                    s_Copies[s] = Copy {};
            }
            for (std::uintptr_t& d : s_Dying)
                d = 0;
            return;
        }
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
            return;
        std::memcpy(s_PlayerPos, st.m_Pos, sizeof(s_PlayerPos));
        if (!coop::config::g_IceSync)
            return;
        PruneDying();
        if (s_Frames % ScanEvery == 1) /* niet samen met bommen en vijanden */
            ScanLocal(stage.m_Revision);
#ifdef COOP_TEST_ICE_LOCAL
        {
            /* Essai (NOTES 6.25) : appui impair, un pilier cree 6 m devant Link, comme par Cryonis ; appui pair, nos piliers
               sont retires. */
            static int s_Step = 0;
            const int step = g_TestStep.load(std::memory_order_acquire);
            if (step != s_Step) {
                s_Step = step;
                if (step % 2 == 1) {
                    float m[12];
                    coop::game::GetActorMtx(st.m_PlayerActor, m);
                    const float at[3] = { m[3] + m[2] * 6.0f, m[7], m[11] + m[10] * 6.0f };
                    const bool ok = coop::game::RequestCreateActorAwake(BlockActor, at);
                    Logging.Log("[botw-coop] ijs : TESTTOOL, pilaar gemaakt op (%.1f, %.1f, %.1f) %s", static_cast<double>(at[0]),
                        static_cast<double>(at[1]), static_cast<double>(at[2]), ok ? "" : "GEWEIGERD");
                } else {
                    for (const std::uintptr_t a : s_Own)
                        if (a != 0 && coop::game::IsActorListed(a))
                            coop::game::DeleteActor(a);
                    Logging.Log("[botw-coop] ijs : TESTTOOL, onze pilaren verwijderd");
                }
            }
        }
#endif
        const auto now = coop::clock::NowMs();
        for (int row = 0; row < coop::players::Max; row++) {
            const auto peerStage = coop::players::RowScope(row, stage);
            for (int s = 0; s < Slots; s++) {
                BreakOwned(s, row, peerStage, now);
                ApplyRemote(row * Slots + s, peerStage);
            }
        }
    }

}
