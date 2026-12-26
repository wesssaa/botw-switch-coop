#include "vanish.hpp"

#include "config.hpp"
#include "game.hpp"
#include "log_budget.hpp"
#include "puzzle_names.hpp"
#include "world_list.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstring>

/* Voir vanish.hpp. */
namespace coop::vanish {

    namespace {
        constexpr float         Radius = 30.0f;     /* objets suivis, et disparition annoncee, a moins de 30 m */
        constexpr float         FarRadius = 60.0f;  /* open wereld, decor met een kaartobject : daar zegt het spel zelf of het kapot is */
        constexpr int           ScanEvery = 6;
        constexpr std::uint64_t PendingFrames = 60; /* retrait demande par l'autre : cherche pendant ~2 s */
        constexpr std::uint64_t EchoFrames = 300;   /* objet retire pour l'autre : jamais annonce pendant ~10 s */

        struct Tracked {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Hash = 0;
            float          m_Pos[3] = {};
            bool           m_Seen = false;
            bool           m_Far = false; /* vu mais hors du rayon : oublie sans annonce */
            std::uint8_t   m_Missed = 0;  /* rondes achter elkaar niet in de lijst */
            bool           m_Wide = false; /* gevolgd tot FarRadius */
            bool           m_Map = false; /* heeft een kaartobject : het spel zegt zelf of het kapot is (ReleaseHook) */
            char           m_Name[40] = {};
        };
        constexpr int MaxTracked = 320, MaxTrackedGreen = 192; /* planten nemen nooit alle plaatsen in (kaart : hoogstens 163 binnen 30 m) */
        Tracked s_Tracked[MaxTracked];
        int s_Count = 0;
        bool s_TableFull = false;

        struct Pending {
            std::uint32_t m_Hash = 0;
            std::uint64_t m_Frame = 0;
        };
        constexpr int MaxPending = 64; /* autant que la file d'arrivee (relecture Codex : une rafale en perdait) */
        Pending s_Pending[MaxPending];

        struct Removed {
            std::uint32_t m_Hash = 0;
            std::uint64_t m_Frame = 0;
        };
        constexpr int MaxRemoved = 64;
        Removed s_Removed[MaxRemoved];
        int s_NextRemoved = 0;

        /* Blijvend kapot, door wie dan ook. In een zaal (geen MainField) alleen toegepast zo lang na het laden. */
        coop::world_list::HashSet s_Gone;
        constexpr std::uint64_t RoomFrames = 450;
        std::uint64_t s_ReadySince = 0; /* 0 = wereld niet klaar */
        bool s_ApplyGone = false;
        coop::world_list::Regrow s_Regrow; /* open wereld */
        coop::world_list::ListWait s_ListWait;
        bool s_Field = false;
        struct Victim {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Hash = 0;
            float          m_Pos[3] = {};
            char           m_Name[40] = {};
        };
        Victim s_Victims[MaxRemoved / 2];
        int s_NumVictims = 0;

        /*
         * Kapot of alleen weggehaald ? Laat een acteur zijn kaartobject los (main+0x15232f8), dan beslist main+0x10a72b8 of het spel
         * hem opnieuw mag neerzetten : tweede argument, of bit 0x200 van het kaartobject. Dat staat aan bij uitladen (afstand,
         * geheugen) en bij een Delete-link van de kaart, zoals bij de 13 FldObj_DamageRock rond een schrijn. Staat het uit, dan
         * blijft hij weg : kapot. Zonder dit onderscheid waren zulke rotsen ook bij de ander weg (sessie 22-12-2026).
         * Kan van een werkthread komen : elke plek is een los getal (HashId, en het beeld waarin het gebeurde).
         */
        constexpr std::uintptr_t ReleaseMapObject = 0x10a72b8;
        constexpr std::uint32_t MapObject_MayReturn = 0x200;
        constexpr std::uint32_t MaxBroken = 256;
        constexpr std::uint8_t BrokenRounds = 10;   /* zo lang (2 s) wachten we op het oordeel van het spel */
        constexpr std::uint32_t BrokenFrames = 300; /* daarna is het oordeel te oud */
        std::atomic<std::uint64_t> s_Broken[MaxBroken] {};
        std::atomic<std::uint32_t> s_NextBroken { 0 };

        HOOK_DEFINE_TRAMPOLINE(ReleaseHook) {
            static void Callback(std::uintptr_t object, std::uint32_t mayReturn) {
                const auto flags = *reinterpret_cast<const volatile std::uint32_t*>(object);
                const auto hash = *reinterpret_cast<const std::uint32_t*>(object + 0x58);
                if ((mayReturn & 1) == 0 && (flags & MapObject_MayReturn) == 0 && hash != 0) {
                    const auto frame = static_cast<std::uint32_t>(g_GameFrame.load(std::memory_order_relaxed));
                    s_Broken[s_NextBroken.fetch_add(1, std::memory_order_relaxed) % MaxBroken].store(
                        static_cast<std::uint64_t>(hash) << 32 | frame, std::memory_order_relaxed);
                }
                Orig(object, mayReturn);
            }
        };

        std::uint64_t s_Frames = 0;

        bool WasBroken(std::uint32_t hash) {
            for (const auto& b : s_Broken) {
                const auto v = b.load(std::memory_order_relaxed);
                if (static_cast<std::uint32_t>(v >> 32) == hash
                    && static_cast<std::uint32_t>(s_Frames) - static_cast<std::uint32_t>(v) <= BrokenFrames)
                    return true;
            }
            return false;
        }

        float s_PlayerPos[3] = {};
        bool s_ReadyLastScan = false;
        coop::log_budget::Budget s_Logs { 100 };

        bool Log() { return s_Logs.Allow(); }

        float Dist2(const float a[3], const float b[3]) {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return dx * dx + dy * dy + dz * dz;
        }

        float Reach2(bool far) { return far ? FarRadius * FarRadius : Radius * Radius; }

        bool Green(const char* name) { return coop::puzzle_names::IsPlant(name) || coop::puzzle_names::IsTreeWithoutStump(name); }

        bool Watched(const char* name) {
            /* Le boulet de canon disparait au tir, puis le jeu en remet un en place. */
            if (std::strcmp(name, "DgnObj_AncientBall_02") == 0)
                return false;
            /* La barriere porte l'interaction du moine qui remet l'embleme a ce joueur. */
            if (std::strcmp(name, "DgnObj_GoalShield_A") == 0)
                return false;
            /* Mecanismes jamais detruits, que le jeu decharge par zones (masquage des salles des Creatures divines).
               Essai rdn9 : J1 franchit la porte de Rudania, son terminal d'entree sort de la liste a 4 m et etait
               annonce comme detruit ; J2 perdait son terminal (porte de voyage). */
            static const char* const Fixtures[] = { "Terminal", "Shutter", "Door", "Reactor", "Elevator", "WarpPoint",
                "Ibutsu", "Remains", "Switch", "MapModel", "Rotate", "Gate",
                "GoalExit" /* sessie 22-12-2026 : weg bij het verlaten van een schrijn */ };
            for (const char* fixture : Fixtures)
                if (std::strstr(name, fixture) != nullptr)
                    return false;
            if (coop::puzzle_names::IsPersonal(name))
                return false;
            return std::strncmp(name, "DgnObj_", 7) == 0 || std::strncmp(name, "FldObj_", 7) == 0
                || coop::puzzle_names::IsExtraDestructible(name) || Green(name);
        }

        /* Een Korok-puzzel hoort bij elke speler. In de open wereld geldt verder alles wat het spel zelf kapot laat. */
        bool Kept(const char* name) {
            return coop::puzzle_names::IsRemembered(name)
                || (s_Field && std::strstr(name, "Korok") == nullptr && !coop::puzzle_names::IsPlant(name));
        }

        bool RemovedForPartner(std::uint32_t hash) {
            for (const Removed& r : s_Removed)
                if (r.m_Hash == hash && s_Frames - r.m_Frame <= EchoFrames)
                    return true;
            return false;
        }

        void NoteRemoved(std::uint32_t hash) {
            Removed& r = s_Removed[s_NextRemoved];
            s_NextRemoved = (s_NextRemoved + 1) % MaxRemoved;
            r.m_Hash = hash;
            r.m_Frame = s_Frames;
        }

        void Announce(const Tracked& t) {
            Msg m;
            m.m_Hash = t.m_Hash;
            m.m_Frame = s_Frames;
            m.m_Keep = coop::puzzle_names::IsRemembered(t.m_Name) || (t.m_Map && Kept(t.m_Name));
            m.m_Field = s_Field;
            if (m.m_Keep) {
                s_Gone.Add(t.m_Hash);
                if (s_Field)
                    s_Regrow.Note(t.m_Hash, t.m_Pos);
            }
            const bool queued = g_Outgoing.Push(m);
            if (Log())
                Logging.Log("[botw-coop] vernietigd object : %s %08x verdwenen op (%.1f, %.1f, %.1f), %s", t.m_Name, t.m_Hash,
                    static_cast<double>(t.m_Pos[0]), static_cast<double>(t.m_Pos[1]), static_cast<double>(t.m_Pos[2]),
                    queued ? "gemeld" : "VERLOREN (wachtrij vol)");
        }

        bool OnScan(const coop::game::ActorInfo& info, void*) {
            /* Adresse deja suivie : comparee a l'acteur qui l'occupe, quel qu'il soit, avant tout filtre (relecture Codex :
               reprise par un acteur non suivi, l'objet detruit passait pour toujours present). */
            for (int i = 0; i < s_Count; i++) {
                Tracked& t = s_Tracked[i];
                if (t.m_Actor != info.m_Actor)
                    continue;
                if (t.m_Hash == info.m_HashId) {
                    std::memcpy(t.m_Pos, info.m_Pos, sizeof(info.m_Pos));
                    t.m_Seen = true; /* toujours la (meme hors du rayon : il sera simplement oublie plus bas) */
                    t.m_Far = Dist2(info.m_Pos, s_PlayerPos) > Reach2(t.m_Wide);
                    return false;
                }
                /* Adresse reprise par un autre acteur : l'ancien objet n'est plus la, Scan decide. */
                t.m_Actor = 0;
                break;
            }
            if (info.m_HashId == 0 || info.m_Name == nullptr)
                return false;
            /* Eerst wat goedkoop is : de namen vergelijken kost het meest, en bijna alles is te ver weg. */
            const float d2 = Dist2(info.m_Pos, s_PlayerPos);
            const bool wide = s_Field && d2 <= FarRadius * FarRadius && coop::puzzle_names::IsFarDecor(info.m_Name);
            const bool near = wide || d2 <= Radius * Radius, gone = s_ApplyGone && s_Gone.Has(info.m_HashId);
            if ((!near && !gone) || !Watched(info.m_Name) || coop::puzzle_names::IsStoryObject(info.m_HashId))
                return false;
            /* Net geladen, maar al kapot in de gezamenlijke wereld : weg, hoe ver ook. */
            if (gone && Kept(info.m_Name)) {
                if (s_ListWait.Waiting(s_Frames))
                    return false;
                using Answer = coop::world_list::Regrow::Answer;
                const Answer answer = s_Field ? s_Regrow.See(info.m_HashId, s_Frames) : Answer::Remove;
                if (answer == Answer::Ask) {
                    Msg m;
                    m.m_Hash = info.m_HashId;
                    m.m_Frame = s_Frames;
                    m.m_Back = true;
                    g_Outgoing.Push(m);
                    if (Log())
                        Logging.Log("[botw-coop] vernietigd object : %s %08x staat er weer, mag dat ?", info.m_Name, info.m_HashId);
                }
                if (answer != Answer::Remove)
                    return false;
                if (s_NumVictims < static_cast<int>(sizeof(s_Victims) / sizeof(s_Victims[0])) && coop::game::GetActorState(info.m_Actor) != 3) {
                    Victim& v = s_Victims[s_NumVictims++];
                    v.m_Actor = info.m_Actor;
                    v.m_Hash = info.m_HashId;
                    std::memcpy(v.m_Pos, info.m_Pos, sizeof(v.m_Pos));
                    std::snprintf(v.m_Name, sizeof(v.m_Name), "%s", info.m_Name);
                }
                return false;
            }
            if (!near)
                return false;
            const int revival = coop::game::GetActorRevivalFlagIndex(info.m_Actor);
            const bool map = revival != -1 && revival != -2; /* -1, -2 : geen (eigen) kaartobject */
            if (!map && d2 > Radius * Radius)
                return false; /* zonder kaartobject telt alleen van dichtbij : verder weg kan hij uitgeladen zijn */
            if (s_Field && !map && coop::puzzle_names::IsExtraDestructible(info.m_Name))
                return false;
            if (Green(info.m_Name) && (!map || s_Count >= MaxTrackedGreen))
                return false; /* zonder kaartobject weten we niet of hij kapot is of alleen uitgeladen */
            if (s_Count >= MaxTracked) {
                s_TableFull = true;
                return false;
            }
            Tracked& t = s_Tracked[s_Count++];
            t = Tracked {};
            t.m_Actor = info.m_Actor;
            t.m_Hash = info.m_HashId;
            std::memcpy(t.m_Pos, info.m_Pos, sizeof(info.m_Pos));
            t.m_Seen = true;
            t.m_Map = map;
            t.m_Wide = wide && map;
            std::snprintf(t.m_Name, sizeof(t.m_Name), "%s", info.m_Name);
            return false;
        }

        void Scan() {
            for (int i = 0; i < s_Count; i++)
                s_Tracked[i].m_Seen = false;
            coop::game::ForEachListedActor(OnScan, nullptr);
            const bool complete = coop::game::ActorListComplete();
            for (int i = 0; i < s_Count;) {
                Tracked& t = s_Tracked[i];
                if (t.m_Seen && !t.m_Far) {
                    t.m_Missed = 0;
                    i++;
                    continue;
                }
                /* Een acteur kan een beeld in de lijst ontbreken (leftovers.hpp) : pas de tweede keer telt, en alleen in een
                   hele lijst. Anders was het voorwerp voor allebei voorgoed weg. */
                if (!t.m_Seen && s_ReadyLastScan && (!complete || ++t.m_Missed < 2)) {
                    i++;
                    continue;
                }
                /* Plus dans la liste (chaque acteur liste passe par OnScan) : detruit, si nous sommes encore pres de sa
                   derniere place (sinon il est decharge). Vu hors du rayon : oublie sans annonce. */
                if (!t.m_Seen && s_ReadyLastScan && Dist2(t.m_Pos, s_PlayerPos) <= Reach2(t.m_Wide) && !RemovedForPartner(t.m_Hash)) {
                    if (!t.m_Map || WasBroken(t.m_Hash)) {
                        Announce(t);
                    } else if (t.m_Missed < BrokenRounds) {
                        i++;
                        continue;
                    } else if (Log()) {
                        Logging.Log("[botw-coop] vernietigd object : %s %08x door het spel zelf weggehaald op (%.1f, %.1f, %.1f), niet gemeld",
                            t.m_Name, t.m_Hash, static_cast<double>(t.m_Pos[0]), static_cast<double>(t.m_Pos[1]), static_cast<double>(t.m_Pos[2]));
                    }
                }
                t = s_Tracked[--s_Count];
            }
            for (int i = 0; i < s_NumVictims; i++) {
                const Victim& v = s_Victims[i];
                const bool ok = coop::game::RemoveMapActor(v.m_Actor);
                NoteRemoved(v.m_Hash);
                if (s_Field)
                    s_Regrow.Note(v.m_Hash, v.m_Pos);
                if (Log())
                    Logging.Log("[botw-coop] vernietigd object : %s %08x was al kapot, meteen weggehaald %s", v.m_Name, v.m_Hash,
                        ok ? "" : "(verdween al)");
            }
            s_NumVictims = 0;
        }

        struct FindCtx {
            int m_Removed = 0;
        };

        bool OnRemove(const coop::game::ActorInfo& info, void* user) {
            bool wanted = false;
            for (const Pending& p : s_Pending)
                wanted |= p.m_Hash != 0 && p.m_Hash == info.m_HashId;
            if (!wanted || info.m_Name == nullptr || !Watched(info.m_Name) || coop::puzzle_names::IsStoryObject(info.m_HashId))
                return false;
            for (Pending& p : s_Pending) {
                if (p.m_Hash == 0 || p.m_Hash != info.m_HashId)
                    continue;
                const bool ok = coop::game::RemoveMapActor(info.m_Actor);
                NoteRemoved(p.m_Hash);
                if (s_Field && s_Gone.Has(p.m_Hash))
                    s_Regrow.Note(p.m_Hash, info.m_Pos);
                if (Log())
                    Logging.Log("[botw-coop] vernietigd object : %s %08x vernietigd bij de partner, hier verwijderd %s",
                        info.m_Name != nullptr ? info.m_Name : "?", p.m_Hash,
                        ok ? "" : "(verdween al)"); /* deleteLater weigert alleen wat het spel zelf al weghaalt (main+0x1514bac) */
                p = Pending {};
                static_cast<FindCtx*>(user)->m_Removed++;
            }
            return false;
        }
    }

    void Install() {
        ReleaseHook::InstallAtOffset(ReleaseMapObject);
    }

    void OnFrame() {
        s_Frames++;
        g_GameFrame.store(s_Frames, std::memory_order_relaxed);
        /* Retraits demandes, dates a leur reception par le fil reseau (relecture Codex) et perimes apres PendingFrames,
           meme pendant un chargement. Une place libre par message ; si tout est occupe, le reste attend dans la file. */
        for (Pending& p : s_Pending)
            if (p.m_Hash != 0 && s_Frames - p.m_Frame > PendingFrames)
                p = Pending {};
        for (;;) {
            Pending* slot = nullptr;
            for (Pending& p : s_Pending)
                if (p.m_Hash == 0) {
                    slot = &p;
                    break;
                }
            Msg in;
            if (slot == nullptr || !g_Incoming.Pop(in))
                break;
            if (in.m_Hash == 0) {
                s_Gone.Clear();
                s_ListWait.Received();
                continue;
            }
            if (in.m_Back) {
                if (s_Gone.Has(in.m_Hash) && Log())
                    Logging.Log("[botw-coop] vernietigd object : %08x mag er weer staan", in.m_Hash);
                s_Gone.Remove(in.m_Hash);
                s_Regrow.Forget(in.m_Hash);
                continue;
            }
            if (in.m_Keep)
                s_Gone.Add(in.m_Hash);
            if (!in.m_Live)
                s_Regrow.Keep(in.m_Hash);
            if (!in.m_Live || s_Frames - in.m_Frame > PendingFrames)
                continue; /* trop vieux : l'objet a pu etre recharge depuis */
            slot->m_Hash = in.m_Hash;
            slot->m_Frame = in.m_Frame;
        }
        if (!coop::game::IsWorldReady()) {
            s_Count = 0;
            s_ReadyLastScan = false;
            s_ReadySince = 0;
            s_ListWait.Loading(s_Frames);
            s_Regrow.Clear();
            return;
        }
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::config::g_VanishSync) {
            s_ReadyLastScan = false;
            return;
        }
        std::memcpy(s_PlayerPos, st.m_Pos, sizeof(s_PlayerPos));
        if (s_ReadySince == 0)
            s_ReadySince = s_Frames;
        s_Field = std::strcmp(coop::game::ReadLoadedStage().m_Key, "MainField") == 0;
        s_ApplyGone = s_Frames - s_ReadySince < RoomFrames || s_Field;
        if (s_Field && s_Frames % 30 == 0)
            s_Regrow.Move(s_PlayerPos);

        bool anyPending = false;
        for (const Pending& p : s_Pending)
            anyPending |= p.m_Hash != 0;
        if (anyPending) {
            FindCtx ctx;
            coop::game::ForEachListedActor(OnRemove, &ctx);
        }

#ifdef COOP_TEST_VANISH
        {
            /* Essai (NOTES 6.28) : chaque appui detruit chez ce joueur l'objet suivi le plus proche (comme brule ou casse). */
            static int s_Step = 0;
            const int step = g_TestStep.load(std::memory_order_acquire);
            if (step != s_Step) {
                s_Step = step;
                int best = -1;
                float bestD2 = 1e12f;
                for (int i = 0; i < s_Count; i++) {
                    const float d2 = Dist2(s_Tracked[i].m_Pos, s_PlayerPos);
                    if (d2 < bestD2 && coop::game::IsActorListed(s_Tracked[i].m_Actor)) {
                        bestD2 = d2;
                        best = i;
                    }
                }
                if (best >= 0) {
                    const bool ok = coop::game::DeleteActor(s_Tracked[best].m_Actor);
                    Logging.Log("[botw-coop] vernietigd object : TESTTOOL, %s %08x vernietigd %s", s_Tracked[best].m_Name,
                        s_Tracked[best].m_Hash, ok ? "" : "(GEWEIGERD)");
                }
            }
        }
#endif

        if (s_Frames % ScanEvery == ScanEvery - 1) { /* niet samen met de rondes van de vijanden */
            Scan();
            if (s_TableFull && Log())
                Logging.Log("[botw-coop] vernietigd object : meer dan %d gevolgde objecten, de volgende worden genegeerd", MaxTracked);
            s_TableFull = false;
            s_ReadyLastScan = true;
        }
    }

    void OnBloodMoon() {
        s_Gone.Clear();
    }

}
