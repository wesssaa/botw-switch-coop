#include "world_probe.hpp"

#ifdef COOP_TEST_KIT

#include "game.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

/* Zie world_probe.hpp. */
namespace coop::world_probe {

    namespace {
        constexpr float Radius = 60.0f;
        constexpr int   ScanEvery = 6;
        constexpr int   MaxLogs = 600;

        enum class Kind { None, Tree, Piece, Fire, Raft };

        struct Seen {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Hash = 0;
            Kind           m_Kind = Kind::None;
            int            m_State = -1;
            int            m_Burning = -1;
            int            m_Boarded = -1; /* vlot : staat Link erop volgens het spel */
            float          m_Pos[3] = {};
            bool           m_Listed = false;
            char           m_Name[48] = {};
        };
        constexpr int MaxSeen = 320;
        Seen s_Seen[MaxSeen];
        int s_Count = 0;
        std::uint64_t s_Frames = 0, s_Revision = 0;
        float s_PlayerPos[3] = {};
        std::uintptr_t s_PlayerActor = 0;
        int s_Logs = 0;

        /* Dichtstbijzijnde geladen boom (die te vellen is), vuur en vlot, ook buiten Radius : om een plek voor een proef te vinden. */
        constexpr int NearestEvery = 300;
        struct Nearest {
            const char*   m_What;
            Kind          m_Kind;
            float         m_Distance = 0.0f;
            float         m_Pos[3] = {};
            std::uint32_t m_Hash = 0;
            char          m_Name[48] = {};
        };
        Nearest s_Nearest[] = { { "boom", Kind::Tree }, { "vuur", Kind::Fire }, { "vlot", Kind::Raft } };
        int s_Trees = 0, s_Fellable = 0, s_LastCode = 0; /* s_LastCode : laatste weigering van FellTree */

        Kind KindOf(const char* name) {
            if (std::strncmp(name, "Obj_Tree", 8) == 0)
                return std::strstr(name, "_Trunk") != nullptr || std::strstr(name, "_Stump") != nullptr ? Kind::Piece : Kind::Tree;
            if (std::strstr(name, "FireWood") != nullptr || std::strstr(name, "TorchStand") != nullptr
                || std::strncmp(name, "Item_CookSet", 12) == 0)
                return Kind::Fire;
            return std::strncmp(name, "Obj_Raft", 8) == 0 ? Kind::Raft : Kind::None;
        }

        float DistanceToPlayer(const float p[3]) {
            const float dx = p[0] - s_PlayerPos[0], dy = p[1] - s_PlayerPos[1], dz = p[2] - s_PlayerPos[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        void Log(const Seen& s, const char* what) {
            if (s_Logs++ < MaxLogs)
                Logging.Log("[botw-coop] meting : %s %08x %s op (%.2f, %.2f, %.2f), %.0f m, toestand %d, brandt %d, opvlot %d, adres %lx", s.m_Name, s.m_Hash,
                    what, static_cast<double>(s.m_Pos[0]), static_cast<double>(s.m_Pos[1]), static_cast<double>(s.m_Pos[2]),
                    static_cast<double>(DistanceToPlayer(s.m_Pos)), s.m_State, s.m_Burning, s.m_Boarded, s.m_Actor);
        }

        bool OnScan(const coop::game::ActorInfo& info, void*) {
            if (info.m_Name == nullptr)
                return false;
            const Kind kind = KindOf(info.m_Name);
            if (kind == Kind::None)
                return false;
            const float distance = DistanceToPlayer(info.m_Pos);
            bool usable = s_Frames % NearestEvery == 0;
            if (usable && kind == Kind::Tree) {
                const int code = coop::game::GetActorState(info.m_Actor) == 1 ? coop::game::FellTree(info.m_Actor, true) : 0;
                usable = code == 1;
                s_Trees++;
                s_Fellable += usable;
                if (code < 0)
                    s_LastCode = code;
            }
            for (Nearest& n : s_Nearest)
                if (usable && n.m_Kind == kind && (n.m_Name[0] == '\0' || distance < n.m_Distance)) {
                    n.m_Distance = distance;
                    std::memcpy(n.m_Pos, info.m_Pos, sizeof(n.m_Pos));
                    n.m_Hash = info.m_HashId;
                    std::snprintf(n.m_Name, sizeof(n.m_Name), "%s", info.m_Name);
                }
            if (!(distance <= Radius))
                return false;
            Seen* s = nullptr;
            for (int i = 0; i < s_Count && s == nullptr; i++)
                if (s_Seen[i].m_Actor == info.m_Actor && s_Seen[i].m_Hash == info.m_HashId
                    && std::strncmp(s_Seen[i].m_Name, info.m_Name, sizeof(s_Seen[i].m_Name) - 1) == 0)
                    s = &s_Seen[i];
            const bool isNew = s == nullptr;
            if (isNew) {
                if (s_Count >= MaxSeen)
                    return false;
                s = &s_Seen[s_Count++];
                *s = Seen {};
                s->m_Actor = info.m_Actor;
                s->m_Hash = info.m_HashId;
                s->m_Kind = kind;
                std::snprintf(s->m_Name, sizeof(s->m_Name), "%s", info.m_Name);
            }
            s->m_Listed = true;
            std::memcpy(s->m_Pos, info.m_Pos, sizeof(s->m_Pos));
            const int state = coop::game::GetActorState(info.m_Actor);
            const int burning = state == 1 ? coop::game::GetActorBurning(info.m_Actor) : -1;
            const int boarded = kind == Kind::Raft ? coop::game::IsPlayerOnRaft(s_PlayerActor) : -1;
            const bool changed = state != s->m_State || burning != s->m_Burning || boarded != s->m_Boarded;
            s->m_Boarded = boarded;
            s->m_State = state;
            s->m_Burning = burning;
            /* Bomen staan er met honderden : alleen verdwijnen en de slaap- of verwijderstand zijn interessant. */
            if (isNew && kind != Kind::Tree)
                Log(*s, "verschenen");
            else if (!isNew && changed)
                Log(*s, "andere toestand");
            return false;
        }
    }

    void OnFrame() {
        s_Frames++;
        const auto stage = coop::game::ReadLoadedStage();
        coop::game::PlayerState st;
        if (stage.m_Revision == 0 || stage.m_Revision != s_Revision || !coop::game::ReadPlayer(st)) {
            s_Revision = stage.m_Revision;
            s_Count = 0;
            return;
        }
        if (s_Frames % ScanEvery != 0)
            return;
        std::memcpy(s_PlayerPos, st.m_Pos, sizeof(s_PlayerPos));
        s_PlayerActor = st.m_PlayerActor;
        for (int i = 0; i < s_Count; i++)
            s_Seen[i].m_Listed = false;
        for (Nearest& n : s_Nearest)
            n.m_Name[0] = '\0';
        s_Trees = s_Fellable = s_LastCode = 0;
        coop::game::ForEachNamedActor([](const char* name) { return KindOf(name) != Kind::None; }, OnScan, nullptr);
        if (s_Frames % NearestEvery == 0) {
            Logging.Log("[botw-coop] meting : %d bomen geladen, %d te vellen, laatste weigering %d", s_Trees, s_Fellable, s_LastCode);
            for (const Nearest& n : s_Nearest)
                if (n.m_Name[0] != '\0')
                    Logging.Log("[botw-coop] meting : dichtstbij %s %s %08x op (%.1f, %.1f, %.1f), %.0f m", n.m_What, n.m_Name, n.m_Hash,
                        static_cast<double>(n.m_Pos[0]), static_cast<double>(n.m_Pos[1]), static_cast<double>(n.m_Pos[2]),
                        static_cast<double>(n.m_Distance));
        }
        for (int i = 0; i < s_Count;) {
            if (s_Seen[i].m_Listed) {
                i++;
                continue;
            }
            if (DistanceToPlayer(s_Seen[i].m_Pos) <= Radius - 5.0f)
                Log(s_Seen[i], "verdwenen");
            s_Seen[i] = s_Seen[--s_Count];
        }
    }

}

#endif
