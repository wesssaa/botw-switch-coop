#include "trees.hpp"

#include "config.hpp"
#include "game.hpp"
#include "log_budget.hpp"
#include "map_objects.hpp"
#include "stuck_trees.hpp"
#include "vanish.hpp"
#include "weapons.hpp"
#include "world_list.hpp"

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
        constexpr float         FallRadius = 200.0f; /* een boom van de partner valt hier tot zo ver */
        constexpr float         SpotRadius = 1.0f;  /* m, horizontaal : stronk op de plek van de boom */
        constexpr float         SpotHeight = 3.0f;
        constexpr int           ScanEvery = 6;
        constexpr std::uint64_t SettleFrames = 60;  /* zo lang moet een boom er al staan (laden : boom en stronk tegelijk) */
        constexpr std::uint64_t KeepFrames = 60;    /* boom al weg, stronk nog in aanmaak */

        constexpr std::uint64_t LiveFrames = 30;      /* verse melding : de boom valt nu, of hij gaat meteen weg */
        constexpr std::uint64_t WakeFrames = 90;      /* slapende boom gewekt : zo lang mag dat duren, anders gaat hij weg */
        constexpr float         SpawnRadius = 100.0f; /* zonder acteur (alleen getekend) : tot hier laten maken, verder gewoon weg */
        constexpr std::uint64_t SpawnAfter = 12;      /* zo lang niet in de lijst : dan is er geen acteur */
        constexpr std::uint64_t SpawnFrames = 150;    /* zo lang mag het maken duren */
        constexpr std::uint64_t KeepOwn = 300;        /* zelf omgehakt : het spel ruimt de oude boom zelf op */
        constexpr std::uint64_t FallTimeout = 60;     /* 2 tot 3 s : staat hij dan nog, dan weggehaald ; normaal is de stronk er na 0,4 s */
        constexpr float         MaxDir = 1000.0f;
        constexpr int           CannotFall = -5;      /* FellTree : deze boom kan niemand omhakken, dus blijft hij staan */
        constexpr std::uint64_t LoadedSettle = 15;    /* na laden : zo snel mogelijk om, maar niet in het eerste beeld */
        constexpr std::uint64_t LoadedFrames = 90;    /* lukt het dan nog niet : gewoon weg */
        constexpr float         FallLength = 25.0f;   /* staat onze speler onder de val, dan valt hij niet */
        constexpr float         FallWidth = 4.0f;

        /*
         * Valrichting. FallStart start de val ; daarna gaat de richting van het boomobject naar de stam (main+0x95163c).
         * Sessie 22-12-2026 : bij elke klap was die richting 0 0 0. Dan kiezen wij er zelf een (van de hakker af), zodat
         * hij bij allebei gelijk is. Actor-taken kunnen op een andere thread lopen : eerst de richting, dan m_Actor.
         */
        constexpr std::uintptr_t FallStart = 0x95157c;
        constexpr std::uintptr_t Tree_Actor = 0x8, Tree_DirPtr = 0x2b8, Tree_Order = 0x140;
        struct Direction {
            std::atomic<std::uintptr_t> m_Actor { 0 };
            float                       m_Dir[3] = {};
            bool                        m_Chosen = false; /* door ons gekozen, het spel had er geen */
        };
        constexpr int MaxDirections = 16;
        Direction s_Give[MaxDirections]; /* spelthread -> hook : bomen die voor de ander vallen */
        Direction s_Own[MaxDirections];  /* hook -> spelthread : bomen die hier zelf omgaan */
        std::atomic<std::uint32_t> s_NextOwn { 0 };

        bool IsZero(const float d[3]) { return d[0] == 0.0f && d[1] == 0.0f && d[2] == 0.0f; }

        std::atomic<float> s_HookPlayer[3];

        /* Eenheidsrichting : van onze speler af als die ernaast staat, anders vast per plek. */
        void ChooseDirection(std::uintptr_t actor, bool nearPlayer, float (&out)[3]) {
            float p[3];
            coop::game::GetActorPos(actor, p);
            out[1] = 0.0f;
            if (nearPlayer) {
                const float x = p[0] - s_HookPlayer[0].load(std::memory_order_relaxed);
                const float z = p[2] - s_HookPlayer[2].load(std::memory_order_relaxed);
                const float d = std::sqrt(x * x + z * z);
                if (d > 0.2f && d < 8.0f && std::fabs(p[1] - s_HookPlayer[1].load(std::memory_order_relaxed)) < 8.0f) {
                    out[0] = x / d;
                    out[2] = z / d;
                    return;
                }
            }
            const float angle = std::fmod(p[0] * 0.37f + p[2] * 0.73f, 6.2831853f);
            out[0] = std::cos(angle);
            out[2] = std::sin(angle);
        }

        HOOK_DEFINE_TRAMPOLINE(FallStartHook) {
            static void Callback(std::uintptr_t tree) {
                bool given = false;
                if (coop::config::g_TreeSync && coop::config::g_TreeFall) {
                    const auto actor = *reinterpret_cast<const std::uintptr_t*>(tree + Tree_Actor);
                    auto* dir = *reinterpret_cast<float* const*>(tree + Tree_DirPtr);
                    for (Direction& d : s_Give)
                        if (actor != 0 && dir != nullptr && d.m_Actor.load(std::memory_order_acquire) == actor) {
                            std::memcpy(dir, d.m_Dir, sizeof(d.m_Dir));
                            given = true;
                        }
                    if (!given && actor != 0 && dir != nullptr) {
                        Direction* slot = nullptr;
                        for (Direction& d : s_Own)
                            if (d.m_Actor.load(std::memory_order_acquire) == actor)
                                slot = &d;
                        const bool chosen = IsZero(dir);
                        if (chosen && slot != nullptr)
                            std::memcpy(dir, slot->m_Dir, sizeof(slot->m_Dir));
                        else if (chosen) {
                            float own[3];
                            ChooseDirection(actor, true, own);
                            std::memcpy(dir, own, sizeof(own));
                        }
                        if (slot == nullptr || !chosen) {
                            Direction& d = slot != nullptr ? *slot : s_Own[s_NextOwn.fetch_add(1, std::memory_order_relaxed) % MaxDirections];
                            d.m_Actor.store(0, std::memory_order_release);
                            std::memcpy(d.m_Dir, dir, sizeof(d.m_Dir));
                            d.m_Chosen = chosen;
                            d.m_Actor.store(actor, std::memory_order_release);
                        }
                    }
                }
                Orig(tree);
                if (given)
                    *reinterpret_cast<std::uint8_t*>(tree + Tree_Order) = 0; /* geen afzender : het spel mag niemand antwoorden */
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

        /* Omgehakt, door wie dan ook : zo'n boom staat hier niet meer, ook niet na laden. */
        coop::world_list::HashSet s_Gone;
        coop::world_list::Regrow s_Regrow;
        coop::world_list::ListWait s_ListWait;
        StuckTrees s_Stuck;

        /*
         * Hoe een boom uit s_Gone omging. Na doodgaan of laden zet het spel hem gaaf terug, terwijl de ander een stronk en een
         * stam ziet : dichtbij laten we hem dan opnieuw vallen, dezelfde kant op. De stam gaat meteen weg als die al kapot was.
         */
        struct Fallen {
            std::uint32_t m_Hash = 0;
            float         m_Dir[3] = {};
            bool          m_NoTrunk = false;
            bool          m_Done = false; /* in deze lading al gevallen of geprobeerd */
        };
        Fallen s_Fallen[coop::world_list::HashSet::MaxCount];
        int s_NumFallen = 0;

        Fallen* FindFallen(std::uint32_t hash) {
            for (int i = 0; i < s_NumFallen; i++)
                if (s_Fallen[i].m_Hash == hash)
                    return &s_Fallen[i];
            return nullptr;
        }

        /* In de lijst, met de valrichting. false : vol. */
        bool AddGone(std::uint32_t hash, const float dir[3], bool done) {
            const bool known = s_Gone.Has(hash);
            if (!s_Gone.Add(hash))
                return false;
            Fallen* f = known ? FindFallen(hash) : nullptr;
            if (f == nullptr) {
                f = &s_Fallen[s_NumFallen++]; /* even groot als s_Gone */
                *f = Fallen {};
                f->m_Hash = hash;
            }
            std::memcpy(f->m_Dir, dir, sizeof(f->m_Dir));
            f->m_Done |= done;
            return true;
        }

        void RemoveGone(std::uint32_t hash) {
            s_Gone.Remove(hash);
            if (Fallen* f = FindFallen(hash); f != nullptr)
                *f = s_Fallen[--s_NumFallen];
        }

        void ClearGone() {
            s_Gone.Clear();
            s_NumFallen = 0;
        }

        /* Uitstel voor een boom uit s_Gone : net gemeld (Waiting), valt voor de ander (Falling), net zelf omgehakt (Own). */
        enum class Step { Waiting, Falling, Own };
        struct Entry {
            std::uint32_t  m_Hash = 0;
            Step           m_Step = Step::Waiting;
            float          m_Dir[3] = {};
            std::uint64_t  m_Until = 0;
            std::uintptr_t m_Actor = 0; /* Falling : sleutel in s_Give, nooit gelezen */
            bool           m_Loaded = false; /* viel eerder al, het spel zette hem bij het laden terug */
            bool           m_Woken = false;  /* sliep, en is door ons gewekt */
            bool           m_Asked = false;  /* had geen acteur : aan het spel gevraagd */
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
        coop::log_budget::Budget s_Logs { 100 };
        float s_MoonTimer = -1.0f, s_MoonTime = 0.0f;

        /* Stammen van bomen die hier omgingen. De stam heeft zelf geen kaartnummer : hij hoort bij het nummer van de boom. */
        struct Trunk {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;
            std::uint32_t  m_Hash = 0;
            float          m_Pos[3] = {};
            std::uint64_t  m_SeenAt = 0;
            bool           m_Remove = false; /* bij de ander kapot */
        };
        constexpr int MaxTrunks = 32;
        constexpr float TrunkRadius = 30.0f;        /* dichterbij verdwenen : kapot, niet ontladen */
        constexpr std::uint64_t TrunkMissing = 12;  /* een meting kan een acteur missen */
        Trunk s_Trunks[MaxTrunks];

        /* Plek van een net kapotgehakte stam, en de houtbundels die daar verschijnen. */
        struct Chopped {
            float         m_Pos[3] = {};
            std::uint64_t m_Frame = 0; /* 0 = leeg */
        };
        constexpr float BundleRadius = 15.0f;       /* een stam is tot ~17 m lang */
        constexpr std::uint64_t BundleFrames = 90;
        Chopped s_Chopped[8];
        int s_NextChopped = 0;
        struct Bundle {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;
            std::uint64_t  m_Since = 0;
            std::uint64_t  m_SeenAt = 0;
            float          m_Pos[3] = {};
            bool           m_Shared = false;
        };
        Bundle s_Bundles[16];

        /* Weggehaalde bomen in dit gebied : het fruit dat eraan hing, laadt soms pas later en zou in de lucht blijven. */
        struct Cleared {
            float m_Pos[3] = {};
            bool  m_Used = false;
        };
        constexpr float FruitRadius = 5.0f;
        constexpr float FruitHeight = 1.0f; /* hoger dan dit boven de voet : hangt aan de boom */
        Cleared s_Cleared[64];
        int s_NextCleared = 0;

        /* Gevonden tijdens een ronde, daarna pas weggehaald. */
        struct Victim {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Hash = 0;
            float          m_Pos[3] = {};
            bool           m_Tree = false;
            char           m_Name[40] = {};
        };
        constexpr int MaxVictims = 32;
        Victim s_Victims[MaxVictims];
        int s_NumVictims = 0;
        int s_VictimLogs = 0; /* een heel bos in een keer mag de andere regels niet opmaken */

        float Flat2(const float a[3], const float b[3]) {
            const float dx = a[0] - b[0], dz = a[2] - b[2];
            return dx * dx + dz * dz;
        }

        void NoteCleared(const float pos[3]) {
            for (const Cleared& c : s_Cleared)
                if (c.m_Used && Flat2(c.m_Pos, pos) < 0.01f)
                    return;
            Cleared& c = s_Cleared[s_NextCleared];
            s_NextCleared = (s_NextCleared + 1) % 64;
            std::memcpy(c.m_Pos, pos, sizeof(c.m_Pos));
            c.m_Used = true;
        }

        void AddVictim(const coop::game::ActorInfo& info, bool tree) {
            if (s_NumVictims >= MaxVictims)
                return; /* de volgende ronde */
            Victim& v = s_Victims[s_NumVictims++];
            v = Victim {};
            v.m_Actor = info.m_Actor;
            v.m_Hash = info.m_HashId;
            v.m_Tree = tree;
            std::memcpy(v.m_Pos, info.m_Pos, sizeof(v.m_Pos));
            std::snprintf(v.m_Name, sizeof(v.m_Name), "%s", info.m_Name);
        }

        /* Fruit van een weggehaalde boom, en niet van een andere boom die er dichterbij staat. */
        bool FruitOfCleared(const float pos[3]) {
            float best = FruitRadius * FruitRadius;
            bool found = false;
            for (const Cleared& c : s_Cleared)
                if (c.m_Used && pos[1] > c.m_Pos[1] + FruitHeight && pos[1] < c.m_Pos[1] + 25.0f && Flat2(pos, c.m_Pos) < best) {
                    best = Flat2(pos, c.m_Pos);
                    found = true;
                }
            for (int i = 0; i < s_NumTrees && found; i++)
                found = Flat2(pos, s_Trees[i].m_Pos) >= best || s_Gone.Has(s_Trees[i].m_Hash);
            return found;
        }

        void SeeTrunk(const coop::game::ActorInfo& info) {
            const std::uint32_t id = coop::game::GetActorId(info.m_Actor);
            Trunk* slot = nullptr;
            for (Trunk& t : s_Trunks) {
                if (t.m_Actor == info.m_Actor && t.m_Id == id) {
                    t.m_SeenAt = s_Frames;
                    std::memcpy(t.m_Pos, info.m_Pos, sizeof(t.m_Pos));
                    return;
                }
                if (t.m_Actor == 0 && slot == nullptr)
                    slot = &t;
            }
            if (slot == nullptr)
                return;
            /* Net gemaakt : hij staat nog op de plek van zijn boom. */
            const std::size_t base = std::strlen(info.m_Name) - std::strlen("_Trunk");
            for (int i = 0; i < s_NumTrees; i++) {
                const Tree& t = s_Trees[i];
                if (Flat2(t.m_Pos, info.m_Pos) > 4.0f || std::strlen(t.m_Name) != base || std::strncmp(t.m_Name, info.m_Name, base) != 0)
                    continue;
                const Fallen* f = FindFallen(t.m_Hash);
                *slot = Trunk { info.m_Actor, id, t.m_Hash, { info.m_Pos[0], info.m_Pos[1], info.m_Pos[2] }, s_Frames,
                    f != nullptr && f->m_NoTrunk };
                return;
            }
        }

        void SeeBundle(const coop::game::ActorInfo& info) {
            const std::uint32_t id = coop::game::GetActorId(info.m_Actor);
            Bundle* slot = nullptr;
            for (Bundle& b : s_Bundles) {
                if (b.m_Actor == info.m_Actor && b.m_Id == id) {
                    b.m_SeenAt = s_Frames;
                    return;
                }
                if (b.m_Actor == 0 && slot == nullptr)
                    slot = &b;
            }
            if (slot != nullptr)
                *slot = Bundle { info.m_Actor, id, s_Frames, s_Frames, { info.m_Pos[0], info.m_Pos[1], info.m_Pos[2] }, false };
        }

        bool Log() { return s_Logs.Allow(); }

        bool EndsWith(const char* name, const char* suffix) {
            const std::size_t len = std::strlen(name), n = std::strlen(suffix);
            return len > n && std::strcmp(name + len - n, suffix) == 0;
        }

        /* Staat onze speler waar deze boom neerkomt ? Een vallende stam doet pijn. */
        bool UnderFall(const float pos[3], const float dir[3]) {
            const float len = std::sqrt(dir[0] * dir[0] + dir[2] * dir[2]);
            const float dx = s_PlayerPos[0] - pos[0], dz = s_PlayerPos[2] - pos[2];
            if (len < 0.01f)
                return dx * dx + dz * dz < FallLength * FallLength; /* richting onbekend */
            const float along = (dx * dir[0] + dz * dir[2]) / len, side = (dx * dir[2] - dz * dir[0]) / len;
            return along > -FallWidth && along < FallLength && std::fabs(side) < FallWidth;
        }

        /* Op de plek van een boom die hier voor de partner valt. */
        bool NearFalling(const float pos[3]) {
            for (int i = 0; i < s_NumTrees; i++) {
                const Entry* e = Flat2(s_Trees[i].m_Pos, pos) <= 4.0f ? FindEntry(s_Trees[i].m_Hash) : nullptr;
                if (e != nullptr && e->m_Step == Step::Falling)
                    return true;
            }
            return false;
        }

        /* Uit de lijst en net geladen : nog een keer laten vallen, zodat hier ook een stronk en een stam liggen. Een poging. */
        bool FallAgain(const coop::game::ActorInfo& info, bool asleep) {
            Fallen* f = FindFallen(info.m_HashId);
            const float dy = info.m_Pos[1] - s_PlayerPos[1];
            if (!coop::config::g_TreeFall || f == nullptr || f->m_Done
                || !(Flat2(info.m_Pos, s_PlayerPos) + dy * dy <= Radius * Radius) || UnderFall(info.m_Pos, f->m_Dir))
                return false;
            Entry* e = FindEntry(0);
            if (e == nullptr || (!asleep && coop::game::FellTree(info.m_Actor, true) != 1)) /* slaapt hij : Serve wekt hem eerst */
                return false;
            f->m_Done = true;
            *e = Entry {};
            e->m_Hash = info.m_HashId;
            std::memcpy(e->m_Dir, f->m_Dir, sizeof(e->m_Dir));
            e->m_Until = s_Frames + LoadedFrames;
            e->m_Loaded = true;
            NoteCleared(info.m_Pos); /* zijn fruit is al een keer gevallen : dat komt er niet nog eens bij */
            return true;
        }

        bool OnScan(const coop::game::ActorInfo& info, void*) {
            if (info.m_Name == nullptr)
                return false;
            const bool tree = std::strncmp(info.m_Name, "Obj_Tree", 8) == 0;
            const bool fruit = !tree && info.m_HashId != 0 && std::strncmp(info.m_Name, "Item_Fruit_", 11) == 0;
            if (!tree && !fruit && std::strcmp(info.m_Name, "Obj_FireWoodBundle") != 0)
                return false;
            if (fruit) {
                if (coop::game::GetActorState(info.m_Actor) != 3 && FruitOfCleared(info.m_Pos))
                    AddVictim(info, false);
                return false;
            }
            /* Al omgehakt in de gezamenlijke wereld : weg, hoe ver ook, zonder val. Code 0 : het spel laat hem net zelf vallen ;
               blijft hij dan toch staan, dan is hij niet meer te kappen en moet hij ook weg. */
            if (tree && s_Gone.Has(info.m_HashId) && FindEntry(info.m_HashId) == nullptr) {
                if (s_ListWait.Waiting(s_Frames))
                    return false;
                using Answer = coop::world_list::Regrow::Answer;
                const Answer answer = s_Regrow.See(info.m_HashId, s_Frames);
                if (answer == Answer::Ask) {
                    Msg m;
                    m.m_Hash = info.m_HashId;
                    m.m_Frame = s_Frames;
                    m.m_Back = true;
                    g_Outgoing.Push(m);
                    if (Log())
                        Logging.Log("[botw-coop] boom : %s %08x staat er weer, mag dat ?", info.m_Name, info.m_HashId);
                }
                if (answer != Answer::Remove)
                    return false;
                const int state = coop::game::GetActorState(info.m_Actor);
                if ((state == 0 || state == 1) && FallAgain(info, state == 0))
                    return false; /* de volgende ronde volgen we hem (Serve) */
                /* Slapend (0) staat hij er ook al : het spel tekent dan zijn vervanger (RemoveMapActor haalt die mee weg). */
                const int code = coop::game::FellTree(info.m_Actor, true);
                if (state >= 0 && state <= 2 && code != CannotFall && (code != 0 || s_Stuck.See(info.m_HashId, s_Frames)))
                    AddVictim(info, true);
                return false;
            }
            const float dx = info.m_Pos[0] - s_PlayerPos[0], dy = info.m_Pos[1] - s_PlayerPos[1], dz = info.m_Pos[2] - s_PlayerPos[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            const bool far = !(d2 <= Radius * Radius);
            /* De stam komt pas na de stronk, als NearFalling hem niet meer kent : ook ver weg moet hij neerkomen. */
            if (tree && d2 > 100.0f && d2 <= FallRadius * FallRadius && EndsWith(info.m_Name, "_Trunk"))
                coop::game::KeepCalculating(info.m_Actor);
            /* Verder weg alleen wat er bij de partner omgaat, met zijn stronk en stam. */
            if (far && (!(d2 <= FallRadius * FallRadius) || !tree
                    || !((info.m_HashId != 0 && FindEntry(info.m_HashId) != nullptr) || NearFalling(info.m_Pos))))
                return false;
            if (!tree) {
                if (info.m_HashId == 0)
                    SeeBundle(info);
                return false;
            }
            if (EndsWith(info.m_Name, "_Trunk")) {
                SeeTrunk(info); /* rolt weg : alleen de stronk telt als bewijs dat de boom om is */
                return false;
            }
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
                t->m_Since = far && s_Frames > SettleFrames ? s_Frames - SettleFrames : s_Frames;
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
                if (e != nullptr && e->m_Step == Step::Falling) {
                    if (Log())
                        Logging.Log("[botw-coop] boom : %s %08x stronk verschenen, gevallen voor de partner (niet teruggestuurd)",
                            best->m_Name, best->m_Hash);
                    best->m_Announced = true;
                    s_Regrow.Note(best->m_Hash, best->m_Pos);
                    Drop(*e); /* gelukt : de oude boom ruimt het spel zelf op */
                }
                return;
            }
            if (s_Frames - best->m_Since < SettleFrames)
                return;
            Msg m;
            m.m_Hash = best->m_Hash;
            m.m_Frame = s_Frames;
            const char* source = "onbekend";
            for (const Direction& d : s_Own)
                if (d.m_Actor.load(std::memory_order_acquire) == best->m_Actor) {
                    std::memcpy(m.m_Dir, d.m_Dir, sizeof(m.m_Dir));
                    source = d.m_Chosen ? "zelf gekozen" : "van het spel";
                }
            for (const float v : m.m_Dir)
                if (!(std::fabs(v) <= MaxDir)) {
                    std::memset(m.m_Dir, 0, sizeof(m.m_Dir));
                    break;
                }
            ForgetDirection(s_Own, best->m_Actor);
            const bool queued = g_Outgoing.Push(m);
            best->m_Announced = true;
            AddGone(best->m_Hash, m.m_Dir, true);
            s_Regrow.Note(best->m_Hash, best->m_Pos);
            if (e == nullptr)
                e = FindEntry(0);
            if (e != nullptr) {
                *e = Entry {};
                e->m_Hash = best->m_Hash;
                e->m_Step = Step::Own;
                e->m_Until = s_Frames + KeepOwn;
            }
            if (Log())
                Logging.Log("[botw-coop] boom : %s %08x omgehakt op (%.1f, %.1f, %.1f), richting (%.2f, %.2f, %.2f) %s, %s", best->m_Name,
                    best->m_Hash, static_cast<double>(best->m_Pos[0]), static_cast<double>(best->m_Pos[1]),
                    static_cast<double>(best->m_Pos[2]), static_cast<double>(m.m_Dir[0]), static_cast<double>(m.m_Dir[1]),
                    static_cast<double>(m.m_Dir[2]), source, queued ? "gemeld" : "VERLOREN (wachtrij vol)");
        }

        /* Hij had om moeten zijn, maar zijn acteur is er niet (meer) : dan tekent het spel weer zijn vervanger. Ook weg. */
        void HideDrawn(std::uint32_t hash, const char* why) {
            const bool asked = coop::map_objects::Ask(hash, s_PlayerPos, 0.0f);
            if (Log())
                Logging.Log("[botw-coop] boom : %08x %s, getekende boom weghalen %s", hash, why, asked ? "" : "GEWEIGERD (te veel tegelijk)");
        }

        void Receive() {
            for (Entry& e : s_Entries)
                if (e.m_Hash != 0 && e.m_Step != Step::Falling && s_Frames > e.m_Until) {
                    if (e.m_Asked)
                        HideDrawn(e.m_Hash, "niet op tijd wakker"); /* staat er wel een acteur, dan haalt de volgende ronde die weg */
                    Drop(e);
                }
            Msg in;
            bool fromList = false;
            while (g_Incoming.Pop(in)) {
                if (!coop::config::g_TreeSync)
                    continue;
                fromList |= !in.m_Live && !in.m_Back;
                if (in.m_Trunk) {
                    for (Trunk& t : s_Trunks)
                        t.m_Remove |= t.m_Actor != 0 && t.m_Hash == in.m_Hash;
                    if (Fallen* f = FindFallen(in.m_Hash); f != nullptr)
                        f->m_NoTrunk = true;
                    continue;
                }
                if (in.m_Hash == 0) {
                    if (!in.m_Live) {
                        ClearGone(); /* de relay begint opnieuw : bloedmaan, of zijn hele lijst volgt */
                        s_ListWait.Received();
                    }
                    continue;
                }
                if (in.m_Back) {
                    if (s_Gone.Has(in.m_Hash) && Log())
                        Logging.Log("[botw-coop] boom : %08x mag er weer staan", in.m_Hash);
                    RemoveGone(in.m_Hash);
                    s_Regrow.Forget(in.m_Hash);
                    continue;
                }
                const bool again = !in.m_Live && s_Regrow.Keep(in.m_Hash);
                if (!AddGone(in.m_Hash, in.m_Dir, in.m_Live) && Log())
                    Logging.Log("[botw-coop] boom : %08x niet onthouden, de lijst is vol (%d)", in.m_Hash, s_Gone.Count());
                if (Fallen* f = again ? FindFallen(in.m_Hash) : nullptr; f != nullptr)
                    f->m_Done = false; /* het spel zette hem hier opnieuw neer */
                /* Uit de lijst van de relay : de volgende ronde beslist (FallAgain, of weg). */
                if (!in.m_Live || !coop::config::g_TreeFall || FindEntry(in.m_Hash) != nullptr)
                    continue;
                Entry* e = FindEntry(0);
                if (e == nullptr)
                    continue;
                e->m_Hash = in.m_Hash;
                std::memcpy(e->m_Dir, in.m_Dir, sizeof(e->m_Dir));
                e->m_Until = s_Frames + LiveFrames;
            }
            if (fromList && Log())
                Logging.Log("[botw-coop] boom : lijst van de server, %d omgehakte bomen", s_Gone.Count());
        }

        void Remove(Tree& t, Entry& e, const char* why) {
            const bool ok = coop::game::RemoveMapActor(t.m_Actor);
            t.m_Announced = true;
            NoteCleared(t.m_Pos);
            s_Regrow.Note(t.m_Hash, t.m_Pos);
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
                coop::game::KeepCalculating(t.m_Actor);
                if (s_Frames > e->m_Until)
                    Remove(t, *e, "viel niet");
                return;
            }
            if (e->m_Loaded && s_Frames - t.m_Since < LoadedSettle)
                return;
            const int state = coop::game::GetActorState(t.m_Actor);
            if (e->m_Asked && state != 0 && state != 1)
                return; /* in de maak */
            if ((!e->m_Loaded && !e->m_Asked && s_Frames - t.m_Since < SettleFrames) || (state != 0 && state != 1)) {
                Drop(*e); /* net geladen, of het spel legt hem net te slapen : de volgende ronde haalt hem zonder val weg */
                return;
            }
            if (state == 0) {
                /* Het spel houdt een boom slapend tot je er vlak bij bent. Eerst wekken ; lukt het niet voor m_Until om is, dan
                   vervalt de regel en haalt de volgende ronde hem weg. */
                const bool ok = coop::game::WakeMapActor(t.m_Actor);
                if (!e->m_Woken) {
                    e->m_Woken = true;
                    e->m_Until = s_Frames + WakeFrames;
                    if (Log())
                        Logging.Log("[botw-coop] boom : %s %08x slaapt op %.1f m, gewekt om te vallen %s", t.m_Name, t.m_Hash,
                            static_cast<double>(std::sqrt(Flat2(t.m_Pos, s_PlayerPos))), ok ? "" : "GEWEIGERD");
                }
                return;
            }
            if (IsZero(e->m_Dir))
                ChooseDirection(t.m_Actor, false, e->m_Dir);
            /* Richting klaar voordat de val begint. */
            Direction* slot = nullptr;
            for (Direction& d : s_Give)
                if (d.m_Actor.load(std::memory_order_relaxed) == 0) {
                    slot = &d;
                    std::memcpy(d.m_Dir, e->m_Dir, sizeof(d.m_Dir));
                    d.m_Actor.store(t.m_Actor, std::memory_order_release);
                    break;
                }
            if (slot == nullptr)
                return; /* zestien bomen tegelijk : lukt het niet voor LiveFrames om is, dan gaat hij gewoon weg */
            coop::game::KeepMapActor(t.m_Actor); /* tot zijn stronk en stam er zijn */
            coop::game::KeepCalculating(t.m_Actor);
            const int fell = coop::game::FellTree(t.m_Actor);
            if (fell <= 0)
                slot->m_Actor.store(0, std::memory_order_release);
            if (fell == CannotFall) {
                if (Log())
                    Logging.Log("[botw-coop] boom : %s %08x kan niemand omhakken, blijft staan", t.m_Name, t.m_Hash);
                RemoveGone(t.m_Hash);
                Drop(*e);
                return;
            }
            if (fell < 0) {
                char why[40];
                std::snprintf(why, sizeof(why), "vallen kan niet, code %d", fell);
                Remove(t, *e, why);
                return;
            }
            t.m_Announced = true;
            if (Log())
                Logging.Log("[botw-coop] boom : %s %08x %s, %s, richting (%.2f, %.2f, %.2f)", t.m_Name, t.m_Hash,
                    e->m_Loaded ? "was al omgehakt en stond er na het laden weer" : "omgehakt bij de partner",
                    fell > 0 ? "valt hier" : "viel hier al", static_cast<double>(e->m_Dir[0]), static_cast<double>(e->m_Dir[1]),
                    static_cast<double>(e->m_Dir[2]));
            if (fell == 0) {
                Drop(*e);
                return;
            }
            e->m_Step = Step::Falling;
            e->m_Actor = t.m_Actor;
            e->m_Until = s_Frames + FallTimeout;
        }

        /* Bomen die bij de partner omgaan en hier geen acteur hebben. */
        void ServeDrawn() {
            for (Entry& e : s_Entries) {
                if (e.m_Hash == 0 || e.m_Step != Step::Waiting || e.m_Loaded || e.m_Woken || e.m_Asked || e.m_Until > s_Frames + LiveFrames - SpawnAfter)
                    continue;
                bool listed = false;
                for (int i = 0; i < s_NumTrees && !listed; i++)
                    listed = s_Trees[i].m_Hash == e.m_Hash;
                if (listed || !coop::map_objects::Ask(e.m_Hash, s_PlayerPos, SpawnRadius))
                    continue;
                e.m_Asked = true;
                e.m_Until = s_Frames + SpawnFrames;
            }
            coop::map_objects::Answer a;
            while (coop::map_objects::Take(a)) {
                using Result = coop::map_objects::Result;
                const char* what = a.m_Result == Result::Spawned ? "had geen acteur, het spel maakt hem nu"
                    : a.m_Result == Result::Hidden               ? "getekende boom weggehaald, met zijn botsing"
                    : a.m_Result == Result::Busy                 ? "heeft al een acteur"
                                                                 : "is hier niet geladen";
                if (Log())
                    Logging.Log("[botw-coop] boom : %08x %s, op %.1f m", a.m_Hash, what,
                        a.m_Result == Result::NotFound ? -1.0 : static_cast<double>(std::sqrt(Flat2(a.m_Pos, s_PlayerPos))));
                if (a.m_Result == Result::Hidden) {
                    NoteCleared(a.m_Pos);
                    s_Regrow.Note(a.m_Hash, a.m_Pos);
                }
                if (a.m_Result == Result::Hidden || a.m_Result == Result::NotFound)
                    if (Entry* e = FindEntry(a.m_Hash); e != nullptr && e->m_Step == Step::Waiting)
                        Drop(*e);
            }
        }

        void ServeTrunks() {
            for (Trunk& t : s_Trunks) {
                if (t.m_Actor == 0)
                    continue;
                if (t.m_SeenAt == s_Frames) {
                    if (t.m_Remove && coop::game::GetActorState(t.m_Actor) != 3) {
                        const bool ok = coop::game::DeleteActor(t.m_Actor);
                        if (Log())
                            Logging.Log("[botw-coop] boom : stam van %08x kapot bij de partner, hier verwijderd %s", t.m_Hash, ok ? "" : "GEWEIGERD");
                    }
                    continue;
                }
                if (s_Frames - t.m_SeenAt < TrunkMissing)
                    continue;
                const float dy = t.m_Pos[1] - s_PlayerPos[1];
                if (!t.m_Remove && Flat2(t.m_Pos, s_PlayerPos) + dy * dy <= TrunkRadius * TrunkRadius) {
                    Msg m;
                    m.m_Hash = t.m_Hash;
                    m.m_Trunk = true;
                    m.m_Frame = s_Frames;
                    const bool queued = g_Outgoing.Push(m);
                    Chopped& c = s_Chopped[s_NextChopped];
                    s_NextChopped = (s_NextChopped + 1) % 8;
                    std::memcpy(c.m_Pos, t.m_Pos, sizeof(c.m_Pos));
                    c.m_Frame = s_Frames;
                    if (Fallen* f = FindFallen(t.m_Hash); f != nullptr)
                        f->m_NoTrunk = true;
                    if (Log())
                        Logging.Log("[botw-coop] boom : stam van %08x hier kapot, %s", t.m_Hash, queued ? "gemeld" : "VERLOREN (wachtrij vol)");
                }
                t = Trunk {};
            }
            for (Bundle& b : s_Bundles) {
                if (b.m_Actor == 0)
                    continue;
                if (b.m_SeenAt != s_Frames) {
                    if (s_Frames - b.m_SeenAt >= TrunkMissing)
                        b = Bundle {};
                    continue;
                }
                if (b.m_Shared || s_Frames - b.m_Since > BundleFrames)
                    continue;
                for (const Chopped& c : s_Chopped)
                    if (c.m_Frame != 0 && s_Frames - c.m_Frame <= BundleFrames && Flat2(c.m_Pos, b.m_Pos) <= BundleRadius * BundleRadius
                        && !b.m_Shared) {
                        b.m_Shared = true;
                        const bool shared = coop::weapons::ShareFromWorld(b.m_Actor);
                        if (Log())
                            Logging.Log("[botw-coop] boom : houtbundel uit onze stam %s", shared ? "wordt gedeeld zodra hij stil ligt" : "niet gedeeld");
                    }
            }
        }

        void RemoveVictims() {
            for (int i = 0; i < s_NumVictims; i++) {
                const Victim& v = s_Victims[i];
                const bool ok = v.m_Tree ? coop::game::RemoveMapActor(v.m_Actor) : coop::game::DeleteActor(v.m_Actor);
                if (v.m_Tree) {
                    NoteCleared(v.m_Pos);
                    s_Regrow.Note(v.m_Hash, v.m_Pos);
                }
                if (s_VictimLogs++ < 80)
                    Logging.Log("[botw-coop] boom : %s %08x %s, meteen weggehaald %s", v.m_Name, v.m_Hash,
                        v.m_Tree ? "was al omgehakt" : "hing aan een omgehakte boom", ok ? "" : "GEWEIGERD");
            }
            s_NumVictims = 0;
        }

        void Reset() {
            s_NumTrees = 0;
            coop::map_objects::Cancel();
            s_ListWait.Loading(s_Frames);
            s_Stuck.Clear();
            s_Regrow.Clear();
            for (Trunk& t : s_Trunks)
                t = Trunk {};
            for (Bundle& b : s_Bundles)
                b = Bundle {};
            for (Chopped& c : s_Chopped)
                c = Chopped {};
            for (Cleared& c : s_Cleared)
                c = Cleared {};
            for (Stump& p : s_Stumps)
                p = Stump {};
            for (int i = 0; i < s_NumFallen; i++)
                s_Fallen[i].m_Done = false;
            for (Entry& e : s_Entries)
                Drop(e); /* na het laden geldt alleen nog de lijst */
            for (Direction& d : s_Own)
                d.m_Actor.store(0, std::memory_order_release);
        }
    }

    void Install() {
        FallStartHook::InstallAtOffset(FallStart);
        coop::map_objects::Install();
    }

    namespace {
        /*
         * Bloedmaan : de timer van het spel was vol en valt terug naar bijna 0, terwijl de tijd doorloopt (zelfde regel als
         * world_regrew in relay.py). Meteen hier wissen, anders halen wij teruggegroeide bomen weg tot de relay hem ook
         * gezien heeft. Doodgaan of een oudere save laden wist niets.
         */
        void WatchBloodMoon() {
            coop::game::WorldState world {};
            if (!coop::game::ReadWorld(world) || !std::isfinite(world.m_BloodMoonTimer))
                return;
            const float now = world.m_BloodMoonTimer;
            const float time = static_cast<float>(world.m_NumberOfDays) * 360.0f + world.m_Time;
            if (s_MoonTimer >= 2000.0f && now < 360.0f && time >= s_MoonTime) {
                Logging.Log("[botw-coop] boom : bloedmaan (timer %.0f -> %.0f), %d omgehakte bomen vergeten", static_cast<double>(s_MoonTimer),
                    static_cast<double>(now), s_Gone.Count());
                ClearGone();
                coop::vanish::OnBloodMoon();
            }
            s_MoonTimer = now;
            s_MoonTime = time;
        }
    }

#if defined(COOP_TEST_KIT)
    namespace {
        /* Meting voor de proef : de dichtstbijzijnde boom en waarom er wel of niets mee gebeurt. */
        struct NearTree {
            coop::game::ActorInfo m_Info {};
            char m_Name[48] = {};
            float m_D2 = 1e12f;
            int m_Seen = 0;
        };

        bool FindNearTree(const coop::game::ActorInfo& info, void* user) {
            auto& near = *static_cast<NearTree*>(user);
            if (info.m_Name == nullptr || std::strncmp(info.m_Name, "Obj_Tree", 8) != 0)
                return false;
            near.m_Seen++;
            const float d2 = Flat2(info.m_Pos, s_PlayerPos);
            if (d2 < near.m_D2) {
                near.m_D2 = d2;
                near.m_Info = info;
                std::snprintf(near.m_Name, sizeof(near.m_Name), "%s", info.m_Name);
            }
            return false;
        }

        void LogNearest() {
            static std::uint64_t s_At = 0;
            if (s_Frames - s_At < 120)
                return;
            s_At = s_Frames;
            NearTree near;
            coop::game::ForEachListedActor(FindNearTree, &near);
            if (near.m_Seen == 0)
                return;
            const Entry* e = FindEntry(near.m_Info.m_HashId);
            Logging.Log("[botw-coop] boommeting : %d in de lijst, dichtstbij %s %08x op %.1f m, status %d, vallen kan %d, weg %d, wacht %d, stap %d, gevolgd %d",
                near.m_Seen, near.m_Name, near.m_Info.m_HashId, static_cast<double>(std::sqrt(near.m_D2)), coop::game::GetActorState(near.m_Info.m_Actor),
                coop::game::FellTree(near.m_Info.m_Actor, true), s_Gone.Has(near.m_Info.m_HashId), s_ListWait.Waiting(s_Frames),
                e != nullptr && near.m_Info.m_HashId != 0 ? static_cast<int>(e->m_Step) : -1, s_NumTrees);
        }
    }
#endif

    void OnFrame() {
        s_Frames = coop::vanish::g_GameFrame.load(std::memory_order_relaxed);
        Receive();
        const auto stage = coop::game::ReadLoadedStage();
        coop::game::PlayerState st;
        if (stage.m_Revision == 0 || stage.m_Revision != s_Revision || !coop::config::g_TreeSync
            || !coop::game::IsWorldReady() || !coop::game::ReadPlayer(st) || st.m_PlayerActor == 0) {
            s_Revision = stage.m_Revision;
            Reset();
            return;
        }
        for (int i = 0; i < 3; i++)
            s_HookPlayer[i].store(st.m_Pos[i], std::memory_order_relaxed);
        if (s_Frames % ScanEvery != 0)
            return;
        WatchBloodMoon();
        std::memcpy(s_PlayerPos, st.m_Pos, sizeof(s_PlayerPos));
        s_Regrow.Move(s_PlayerPos);
#if defined(COOP_TEST_KIT)
        LogNearest();
#endif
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
                if (Entry* e = FindEntry(t.m_Hash); e != nullptr && e->m_Step == Step::Falling) {
                    HideDrawn(t.m_Hash, "verdween tijdens het vallen, zonder stronk");
                    Drop(*e);
                }
                t = s_Trees[--s_NumTrees];
            } else {
                i++;
            }
        }
        ServeDrawn();
        ServeTrunks();
        RemoveVictims();
        if (s_TableFull && Log())
            Logging.Log("[botw-coop] boom : tabel vol (%d bomen, %d stronken), de volgende worden genegeerd", MaxTrees, MaxStumps);
        s_TableFull = false;
    }

}
