#include "trees.hpp"

#include "config.hpp"
#include "game.hpp"
#include "vanish.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

/* Zie trees.hpp. Afstanden en tijden : keuzes, geen metingen. */
namespace coop::trees {

    namespace {
        constexpr float         Radius = 60.0f;
        constexpr float         SpotRadius = 1.0f;  /* m, horizontaal : stronk op de plek van de boom */
        constexpr float         SpotHeight = 3.0f;
        constexpr int           ScanEvery = 6;
        constexpr std::uint64_t SettleFrames = 60;  /* zo lang moet een boom er al staan (laden : boom en stronk tegelijk) */
        constexpr std::uint64_t KeepFrames = 60;    /* boom al weg, stronk nog in aanmaak */

        constexpr std::uint64_t KeepMessage = 18000;  /* ~10 min : boom van de ander die hier nog niet geladen is */
        constexpr std::uint64_t KeepOwn = 300;        /* zelf omgehakt : melding van dezelfde boom van de ander genegeerd */
        constexpr std::uint64_t FallTimeout = 600;    /* valt hij dan nog niet, dan weggehaald */
        constexpr float         MaxDir = 1000.0f;

        /*
         * Valrichting. Het boomobject schrijft hem elk beeld (0 0 0 zonder klap), roept bij leven <= 0 FallStart aan en
         * geeft hem daarna in hetzelfde beeld aan de stam (main+0x95163c). FallStart ligt er dus precies tussen.
         * Actor-taken kunnen op een andere thread lopen : plek eerst vullen, dan pas m_Actor (release).
         */
        constexpr std::uintptr_t FallStart = 0x95157c;
        constexpr std::uintptr_t Tree_Actor = 0x8, Tree_DirPtr = 0x2b8;
        struct Direction {
            std::atomic<std::uintptr_t> m_Actor { 0 };
            float                       m_Dir[3] = {};
        };
        constexpr int MaxDirections = 16;
        Direction s_Give[MaxDirections]; /* spelthread -> hook : bomen die voor de ander vallen */
        Direction s_Own[MaxDirections];  /* hook -> spelthread : bomen die hier zelf omgaan */
        std::atomic<std::uint32_t> s_NextOwn { 0 };

        bool IsZero(const float d[3]) { return d[0] == 0.0f && d[1] == 0.0f && d[2] == 0.0f; }

        HOOK_DEFINE_TRAMPOLINE(FallStartHook) {
            static void Callback(std::uintptr_t tree) {
                if (coop::config::g_TreeSync && coop::config::g_TreeFall) {
                    const auto actor = *reinterpret_cast<const std::uintptr_t*>(tree + Tree_Actor);
                    auto* dir = *reinterpret_cast<float* const*>(tree + Tree_DirPtr);
                    bool given = false;
                    for (Direction& d : s_Give)
                        if (actor != 0 && dir != nullptr && d.m_Actor.load(std::memory_order_acquire) == actor) {
                            std::memcpy(dir, d.m_Dir, sizeof(d.m_Dir));
                            given = true;
                        }
                    if (!given && actor != 0 && dir != nullptr && !IsZero(dir)) {
                        bool known = false;
                        for (const Direction& d : s_Own)
                            known |= d.m_Actor.load(std::memory_order_acquire) == actor;
                        if (!known) {
                            Direction& d = s_Own[s_NextOwn.fetch_add(1, std::memory_order_relaxed) % MaxDirections];
                            d.m_Actor.store(0, std::memory_order_release);
                            std::memcpy(d.m_Dir, dir, sizeof(d.m_Dir));
                            d.m_Actor.store(actor, std::memory_order_release);
                        }
                    }
                }
                Orig(tree);
            }
        };

        void ForgetDirection(Direction (&table)[MaxDirections], std::uintptr_t actor) {
            for (Direction& d : table)
                if (d.m_Actor.load(std::memory_order_relaxed) == actor)
                    d.m_Actor.store(0, std::memory_order_release);
        }

        struct Tree {
            std::uintptr_t m_Actor = 0; /* alleen geldig in het beeld m_SeenAt */
            std::uint32_t m_Hash = 0;
            float         m_Pos[3] = {};
            std::uint64_t m_Since = 0;
            std::uint64_t m_SeenAt = 0;
            bool          m_Announced = false;
            char          m_Name[40] = {};
        };
        constexpr int MaxTrees = 192;
        Tree s_Trees[MaxTrees];
        int s_NumTrees = 0;

        /* Stronken die er al waren, op adres. */
        struct Stump {
            std::uintptr_t m_Actor = 0;
            float          m_Pos[3] = {};
            bool           m_Seen = false;
            bool           m_New = false;
        };
        constexpr int MaxStumps = 64;
        Stump s_Stumps[MaxStumps];

        /* Bomen van de ander (Waiting, Falling) en net zelf omgehakt (Own), op HashId. */
        enum class Step { Waiting, Falling, Own };
        struct Entry {
            std::uint32_t  m_Hash = 0;
            Step           m_Step = Step::Waiting;
            float          m_Dir[3] = {};
            std::uint64_t  m_Until = 0;
            std::uintptr_t m_Actor = 0; /* Falling : sleutel in s_Give, nooit gelezen */
        };
        constexpr int MaxEntries = 160;
        Entry s_Entries[MaxEntries];

        Entry* FindEntry(std::uint32_t hash) {
            for (Entry& e : s_Entries)
                if (e.m_Hash == hash)
                    return &e;
            return nullptr;
        }

        void Drop(Entry& e) {
            if (e.m_Step == Step::Falling)
                ForgetDirection(s_Give, e.m_Actor);
            e = Entry {};
        }

        std::uint64_t s_Frames = 0;
        std::uint64_t s_Revision = 0;
        float s_PlayerPos[3] = {};
        bool s_TableFull = false;
        int s_Logs = 0;

        bool Log() { return s_Logs++ < 80; }

        bool EndsWith(const char* name, const char* suffix) {
            const std::size_t len = std::strlen(name), n = std::strlen(suffix);
            return len > n && std::strcmp(name + len - n, suffix) == 0;
        }

        bool OnScan(const coop::game::ActorInfo& info, void*) {
            if (info.m_Name == nullptr || std::strncmp(info.m_Name, "Obj_Tree", 8) != 0)
                return false;
            const float dx = info.m_Pos[0] - s_PlayerPos[0], dy = info.m_Pos[1] - s_PlayerPos[1], dz = info.m_Pos[2] - s_PlayerPos[2];
            if (!(dx * dx + dy * dy + dz * dz <= Radius * Radius))
                return false;
            if (EndsWith(info.m_Name, "_Trunk"))
                return false; /* rolt weg of wordt gedragen : alleen de stronk telt als bewijs */
            if (EndsWith(info.m_Name, "_Stump")) {
                Stump* slot = nullptr;
                for (Stump& p : s_Stumps) {
                    if (p.m_Actor == info.m_Actor) {
                        p.m_Seen = true;
                        return false;
                    }
                    if (p.m_Actor == 0 && slot == nullptr)
                        slot = &p;
                }
                if (slot == nullptr) {
                    s_TableFull = true;
                    return false;
                }
                slot->m_Actor = info.m_Actor;
                std::memcpy(slot->m_Pos, info.m_Pos, sizeof(slot->m_Pos));
                slot->m_Seen = slot->m_New = true;
                return false;
            }
            if (info.m_HashId == 0)
                return false;
            Tree* t = nullptr;
            for (int i = 0; i < s_NumTrees && t == nullptr; i++)
                if (s_Trees[i].m_Hash == info.m_HashId)
                    t = &s_Trees[i];
            if (t == nullptr) {
                if (s_NumTrees >= MaxTrees) {
                    s_TableFull = true;
                    return false;
                }
                t = &s_Trees[s_NumTrees++];
                *t = Tree {};
                t->m_Hash = info.m_HashId;
                t->m_Since = s_Frames;
                std::snprintf(t->m_Name, sizeof(t->m_Name), "%s", info.m_Name);
            }
            std::memcpy(t->m_Pos, info.m_Pos, sizeof(t->m_Pos));
            t->m_Actor = info.m_Actor;
            t->m_SeenAt = s_Frames;
            return false;
        }

        /* Boom op de plek van deze nieuwe stronk : omgehakt, een keer melden. */
        void MatchStump(const Stump& p) {
            Tree* best = nullptr;
            float bestD2 = SpotRadius * SpotRadius;
            for (int i = 0; i < s_NumTrees; i++) {
                Tree& t = s_Trees[i];
                const float dx = t.m_Pos[0] - p.m_Pos[0], dz = t.m_Pos[2] - p.m_Pos[2];
                if (dx * dx + dz * dz > bestD2 || std::fabs(t.m_Pos[1] - p.m_Pos[1]) > SpotHeight)
                    continue;
                bestD2 = dx * dx + dz * dz;
                best = &t;
            }
            if (best == nullptr)
                return;
            Entry* e = FindEntry(best->m_Hash);
            if (best->m_Announced || (e != nullptr && e->m_Step == Step::Falling)) {
                if (e != nullptr && e->m_Step == Step::Falling && Log())
                    Logging.Log("[botw-coop] boom : %s %08x stronk verschenen, gevallen voor de partner (niet teruggestuurd)",
                        best->m_Name, best->m_Hash);
                return;
            }
            if (s_Frames - best->m_Since < SettleFrames)
                return;
            Msg m;
            m.m_Hash = best->m_Hash;
            m.m_Frame = s_Frames;
            for (const Direction& d : s_Own)
                if (d.m_Actor.load(std::memory_order_acquire) == best->m_Actor)
                    std::memcpy(m.m_Dir, d.m_Dir, sizeof(m.m_Dir));
            for (const float v : m.m_Dir)
                if (!(std::fabs(v) <= MaxDir)) {
                    std::memset(m.m_Dir, 0, sizeof(m.m_Dir));
                    break;
                }
            ForgetDirection(s_Own, best->m_Actor);
            const bool queued = g_Outgoing.Push(m);
            best->m_Announced = true;
            if (e == nullptr)
                e = FindEntry(0);
            if (e != nullptr) {
                *e = Entry {};
                e->m_Hash = best->m_Hash;
                e->m_Step = Step::Own;
                e->m_Until = s_Frames + KeepOwn;
            }
            if (Log())
                Logging.Log("[botw-coop] boom : %s %08x omgehakt op (%.1f, %.1f, %.1f), richting (%.2f, %.2f, %.2f), %s", best->m_Name,
                    best->m_Hash, static_cast<double>(best->m_Pos[0]), static_cast<double>(best->m_Pos[1]),
                    static_cast<double>(best->m_Pos[2]), static_cast<double>(m.m_Dir[0]), static_cast<double>(m.m_Dir[1]),
                    static_cast<double>(m.m_Dir[2]), queued ? "gemeld" : "VERLOREN (wachtrij vol)");
        }

        void Receive() {
            for (Entry& e : s_Entries)
                if (e.m_Hash != 0 && e.m_Step != Step::Falling && s_Frames > e.m_Until)
                    Drop(e);
            Msg in;
            while (g_Incoming.Pop(in)) {
                if (in.m_Hash == 0 || !coop::config::g_TreeSync || FindEntry(in.m_Hash) != nullptr)
                    continue; /* al bekend, of net zelf omgehakt */
                Entry* e = FindEntry(0);
                if (e == nullptr) {
                    if (Log())
                        Logging.Log("[botw-coop] boom : %08x van de partner genegeerd, al %d in de wacht", in.m_Hash, MaxEntries);
                    continue;
                }
                e->m_Hash = in.m_Hash;
                std::memcpy(e->m_Dir, in.m_Dir, sizeof(e->m_Dir));
                e->m_Until = s_Frames + KeepMessage;
            }
        }

        void Remove(Tree& t, Entry& e, const char* why) {
            const bool ok = coop::game::DeleteActor(t.m_Actor);
            t.m_Announced = true;
            if (Log())
                Logging.Log("[botw-coop] boom : %s %08x omgehakt bij de partner, hier verwijderd %s (%s)", t.m_Name, t.m_Hash,
                    ok ? "" : "GEWEIGERD", why);
            Drop(e);
        }

        /* Alleen bomen die dit beeld gezien zijn : hun adres is dan nog geldig. */
        void Serve(Tree& t) {
            Entry* e = FindEntry(t.m_Hash);
            if (e == nullptr || e->m_Step == Step::Own)
                return;
            if (e->m_Step == Step::Falling) {
                if (s_Frames > e->m_Until)
                    Remove(t, *e, "viel niet");
                return;
            }
            if (s_Frames - t.m_Since < SettleFrames || coop::game::GetActorState(t.m_Actor) != 1)
                return;
            if (!coop::config::g_TreeFall) {
                Remove(t, *e, "tree_fall uit");
                return;
            }
            /* Richting klaar voordat het leven op 0 staat. */
            Direction* slot = nullptr;
            if (!IsZero(e->m_Dir))
                for (Direction& d : s_Give)
                    if (d.m_Actor.load(std::memory_order_relaxed) == 0) {
                        slot = &d;
                        std::memcpy(d.m_Dir, e->m_Dir, sizeof(d.m_Dir));
                        d.m_Actor.store(t.m_Actor, std::memory_order_release);
                        break;
                    }
            const int fell = coop::game::FellTree(t.m_Actor);
            if (fell <= 0 && slot != nullptr)
                slot->m_Actor.store(0, std::memory_order_release);
            if (fell < 0) {
                char why[40];
                std::snprintf(why, sizeof(why), "vallen kan niet, code %d", fell);
                Remove(t, *e, why);
                return;
            }
            t.m_Announced = true;
            if (Log())
                Logging.Log("[botw-coop] boom : %s %08x omgehakt bij de partner, %s, richting (%.2f, %.2f, %.2f)%s", t.m_Name, t.m_Hash,
                    fell > 0 ? "valt hier" : "viel hier al", static_cast<double>(e->m_Dir[0]), static_cast<double>(e->m_Dir[1]),
                    static_cast<double>(e->m_Dir[2]), slot == nullptr ? " niet meegegeven" : "");
            if (fell == 0) {
                Drop(*e);
                return;
            }
            e->m_Step = Step::Falling;
            e->m_Actor = t.m_Actor;
            e->m_Until = s_Frames + FallTimeout;
        }

        void Reset() {
            s_NumTrees = 0;
            for (Stump& p : s_Stumps)
                p = Stump {};
            for (Entry& e : s_Entries)
                if (e.m_Step == Step::Falling)
                    Drop(e);
            for (Direction& d : s_Own)
                d.m_Actor.store(0, std::memory_order_release);
        }
    }

    void Install() {
        FallStartHook::InstallAtOffset(FallStart);
    }

    void OnBloodMoon() {
        for (Entry& e : s_Entries)
            if (e.m_Hash != 0 && e.m_Step == Step::Waiting)
                Drop(e);
    }

    void OnFrame() {
        s_Frames = coop::vanish::g_GameFrame.load(std::memory_order_relaxed);
        Receive();
        const auto stage = coop::game::ReadLoadedStage();
        coop::game::PlayerState st;
        if (stage.m_Revision == 0 || stage.m_Revision != s_Revision || !coop::config::g_TreeSync
            || !coop::game::ReadPlayer(st) || st.m_PlayerActor == 0) {
            s_Revision = stage.m_Revision;
            Reset();
            return;
        }
        if (s_Frames % ScanEvery != 0)
            return;
        std::memcpy(s_PlayerPos, st.m_Pos, sizeof(s_PlayerPos));
        for (Stump& p : s_Stumps)
            p.m_Seen = p.m_New = false;
        coop::game::ForEachListedActor(OnScan, nullptr);
        for (Stump& p : s_Stumps) {
            if (p.m_Actor != 0 && !p.m_Seen)
                p = Stump {};
            else if (p.m_New)
                MatchStump(p);
        }
        for (int i = 0; i < s_NumTrees;) {
            Tree& t = s_Trees[i];
            if (t.m_SeenAt == s_Frames)
                Serve(t);
            if (s_Frames - t.m_SeenAt > KeepFrames) {
                if (Entry* e = FindEntry(t.m_Hash); e != nullptr && e->m_Step == Step::Falling)
                    Drop(*e);
                t = s_Trees[--s_NumTrees];
            } else {
                i++;
            }
        }
        if (s_TableFull && Log())
            Logging.Log("[botw-coop] boom : tabel vol (%d bomen, %d stronken), de volgende worden genegeerd", MaxTrees, MaxStumps);
        s_TableFull = false;
    }

}
