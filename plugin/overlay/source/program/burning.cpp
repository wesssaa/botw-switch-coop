#include "burning.hpp"

#include "player_rows.hpp"

#include "champion_fx.hpp"
#include "config.hpp"
#include "game.hpp"
#include "log_budget.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

/* Zie burning.hpp. Afstanden en tijden : keuzes, geen metingen. */
namespace coop::burning {

    namespace {
        constexpr float         Radius = 80.0f; /* m : zover melden wij wat brandt, en tonen wij de vlam van de ander */
        constexpr int           ScanEvery = 10;
        constexpr std::uint64_t EffectRetry = 30;

        struct Own {
            std::uint32_t m_Hash = 0;
            int           m_Told = 0;
            std::uint64_t m_SentAt = 0, m_SeenAt = 0;
        };
        struct Shown {
            std::uint32_t  m_Hash = 0;
            std::uintptr_t m_Actor = 0;
            int            m_Fire = 0;
            std::uint64_t  m_HeardAt = 0, m_SeenAt = 0, m_StartedAt = 0;
            coop::champion_fx::Handle m_Flame;
        };
        Own s_Own[24];
        Shown s_Shown[48];
        std::uint64_t s_Frames = 0;
        std::uint64_t s_Revision = 0;
        float s_PlayerPos[3] = {};
        coop::log_budget::Budget s_Logs { 60 };

        void Tell(const coop::session::SpatialScope& peer, std::uint32_t hash, int fire) {
            g_Outgoing.Push({ peer, hash, fire, s_Frames });
        }

        Own* FindOwn(std::uint32_t hash, bool create) {
            Own* free = nullptr;
            for (Own& o : s_Own)
                if (o.m_Hash == hash)
                    return &o;
                else if (o.m_Hash == 0 && free == nullptr)
                    free = &o;
            if (!create || free == nullptr)
                return nullptr;
            *free = Own {};
            free->m_Hash = hash;
            return free;
        }

        void Drop(Shown& sh) {
            coop::champion_fx::Fade(sh.m_Flame);
            sh = Shown {};
        }

        void UpdateFlame(Shown& sh, const coop::game::ActorInfo& info, int here) {
            if (sh.m_Actor != info.m_Actor) { /* opnieuw geladen : het oude effect ging met de acteur mee */
                coop::champion_fx::Fade(sh.m_Flame);
                sh.m_Flame = {};
                sh.m_Actor = info.m_Actor;
                sh.m_StartedAt = 0;
            }
            sh.m_SeenAt = s_Frames;
            if (here > 0) { /* brandt hier zelf ook al */
                coop::champion_fx::Fade(sh.m_Flame);
                return;
            }
            if (coop::champion_fx::Alive(sh.m_Flame) || (sh.m_StartedAt != 0 && s_Frames - sh.m_StartedAt < EffectRetry))
                return;
            const bool first = sh.m_StartedAt == 0;
            sh.m_StartedAt = s_Frames;
            const auto user = coop::champion_fx::EffectUser(info.m_Actor);
            sh.m_Flame = {};
            if (user != 0)
                coop::champion_fx::Create(user, sh.m_Fire == 2 ? "Chemical_BlueFire" : "Chemical_Fire", sh.m_Flame);
            if (first && s_Logs.Allow())
                Logging.Log("[botw-coop] brand : %s %08x brandt bij de partner, vlam %s", info.m_Name, sh.m_Hash,
                    sh.m_Flame.m_Effect != 0 ? "aan" : "NIET GELUKT");
        }

        bool OnScan(const coop::game::ActorInfo& info, void* user) {
            if (info.m_Name == nullptr || info.m_HashId == 0 || !IsShared(info.m_Name))
                return false;
            const float dx = info.m_Pos[0] - s_PlayerPos[0], dy = info.m_Pos[1] - s_PlayerPos[1], dz = info.m_Pos[2] - s_PlayerPos[2];
            if (dx * dx + dy * dy + dz * dz > Radius * Radius || coop::game::GetActorState(info.m_Actor) != 1)
                return false;
            const int fire = coop::game::GetActorFire(info.m_Actor);
            if (fire < 0)
                return false;
            if (Own* o = FindOwn(info.m_HashId, fire > 0); o != nullptr) {
                o->m_SeenAt = s_Frames;
                if (ShouldSend(fire, o->m_Told, s_Frames, o->m_SentAt)) {
                    if (fire != o->m_Told && s_Logs.Allow())
                        Logging.Log("[botw-coop] brand : %s %08x %s hier op (%.1f, %.1f, %.1f), gemeld", info.m_Name, info.m_HashId,
                            fire > 0 ? "brandt" : "is uit", static_cast<double>(info.m_Pos[0]), static_cast<double>(info.m_Pos[1]),
                            static_cast<double>(info.m_Pos[2]));
                    Tell(*static_cast<const coop::session::SpatialScope*>(user), info.m_HashId, fire);
                    o->m_Told = fire;
                    o->m_SentAt = s_Frames;
                }
                if (fire == 0)
                    *o = Own {};
            }
            for (Shown& sh : s_Shown)
                if (sh.m_Hash == info.m_HashId)
                    UpdateFlame(sh, info, fire);
            return false;
        }

        void Receive(const coop::session::SpatialScope& peer) {
            Msg in;
            for (int i = 0; i < 64 && g_Incoming.Pop(in); i++) {
                if (!in.m_Scope.Matches(peer))
                    continue;
                Shown* slot = nullptr;
                for (Shown& sh : s_Shown)
                    if (sh.m_Hash == in.m_Hash) {
                        slot = &sh;
                        break;
                    } else if (sh.m_Hash == 0 && slot == nullptr) {
                        slot = &sh;
                    }
                if (slot == nullptr || (slot->m_Hash == 0 && in.m_Fire == 0))
                    continue;
                if (slot->m_Hash != 0 && slot->m_Fire != in.m_Fire)
                    Drop(*slot);
                if (in.m_Fire == 0)
                    continue;
                slot->m_Hash = in.m_Hash;
                slot->m_Fire = in.m_Fire;
                slot->m_HeardAt = s_Frames;
            }
        }
    }

    void OnFrame() {
        s_Frames++;
        g_GameFrame.store(s_Frames, std::memory_order_relaxed);
        if (!coop::config::g_FireSync)
            return;
        const auto stage = coop::game::ReadLoadedStage();
        if (stage.m_Revision == 0 || stage.m_Revision != s_Revision) {
            s_Revision = stage.m_Revision;
            for (Own& o : s_Own)
                o = Own {};
            for (Shown& sh : s_Shown)
                sh = Shown {}; /* de acteurs en hun effecten zijn met de wereld weg */
            return;
        }
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
            return;
        const auto peer = coop::players::WorldScope(stage);
        Receive(peer);
        if (s_Frames % ScanEvery != 7)
            return;
        std::memcpy(s_PlayerPos, st.m_Pos, sizeof(s_PlayerPos));
        coop::game::ForEachNamedActor(IsShared, OnScan, const_cast<coop::session::SpatialScope*>(&peer));
        for (Own& o : s_Own)
            if (o.m_Hash != 0 && s_Frames - o.m_SeenAt > ScanEvery * 3) { /* opgebrand, ontladen of te ver */
                Tell(peer, o.m_Hash, 0);
                o = Own {};
            }
        for (Shown& sh : s_Shown)
            if (sh.m_Hash != 0 && s_Frames - sh.m_HeardAt > StaleFrames)
                Drop(sh);
    }

}
