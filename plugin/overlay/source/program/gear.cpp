#include "gear.hpp"
#include "anim_state.hpp"
#include "cutscene.hpp"
#include "flags.hpp"
#include "notify.hpp"
#include "warp_look.hpp"

#include "config.hpp"
#include "game.hpp"
#include "clock.hpp"
#include "leftovers.hpp"
#include "minigame_guard.hpp"
#include "model_calc.hpp"
#include "players.hpp"
#include "pops.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <cstdio>
#include <cstring>

/* Alleen voor testbouwen met COOP_TEST_GEAR. */
#ifndef COOP_TEST_GEAR_SET
#define COOP_TEST_GEAR_SET "Armor_001_Head", "Armor_001_Upper", "Armor_001_Lower"
#endif

namespace coop::gear {

    namespace {

        /* CRC32 standard (polynome 0xEDB88320), celui de tools/build_puppet.py (zlib.crc32). */
        constexpr std::uint32_t Crc32(const char* text) {
            std::uint32_t crc = 0xFFFFFFFFu;
            for (; *text != '\0'; text++) {
                crc ^= static_cast<std::uint8_t>(*text);
                for (int k = 0; k < 8; k++)
                    crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
            }
            return ~crc;
        }

        /* Emplacement d'une piece d'apres la fin de son nom ; -1 si ce n'est pas une piece portable. */
        int SlotOf(const char* name) {
            if (std::strncmp(name, "Armor_", 6) != 0 || std::strncmp(name, "Armor_Default", 13) == 0)
                return -1;
            const std::size_t len = strnlen(name, 64);
            const auto endsWith = [&](const char* tail) {
                const std::size_t n = std::strlen(tail);
                return len > n && std::strcmp(name + len - n, tail) == 0;
            };
            if (endsWith("_Head") || endsWith("_Head_B"))
                return 0;
            if (endsWith("_Upper"))
                return 1;
            if (endsWith("_Lower"))
                return 2;
            return -1;
        }

        /* ---- Joueur local ---- */

        constexpr int ScanEvery = 30;      /* images (1 s a 30 Hz) */
        constexpr int OffSettle = 90;      /* une piece retiree doit l'etre 3 s (chargements) */
        constexpr float WornRadius = 0.5f; /* piece portee : a moins de 0,5 m de l'origine de Link */

        std::uint64_t s_LocalFrames = 0;
        std::uint32_t s_Worn[Slots] = {};
        std::uint64_t s_OffSince[Slots] = {};
        int s_LocalLogs = 0;

        struct ScanCtx {
            float m_Pos[3];
            std::uint32_t m_Found[Slots];
            char m_Names[Slots][48];
        };

        bool ScanActor(const coop::game::ActorInfo& info, void* user) {
            auto& ctx = *static_cast<ScanCtx*>(user);
            const int s = SlotOf(info.m_Name);
            if (s < 0)
                return false;
            const float dx = info.m_Pos[0] - ctx.m_Pos[0], dy = info.m_Pos[1] - ctx.m_Pos[1], dz = info.m_Pos[2] - ctx.m_Pos[2];
            if (dx * dx + dy * dy + dz * dz > WornRadius * WornRadius)
                return false;
            ctx.m_Found[s] = Crc32(info.m_Name);
            std::strncpy(ctx.m_Names[s], info.m_Name, sizeof(ctx.m_Names[s]) - 1);
            return false;
        }

        /* ---- Partenaire ---- */

        /*
         * Per plek : m_Shown is het stuk dat de pop draagt, m_Next het stuk dat eraan komt, m_Spare het vorige. Het oude blijft staan
         * tot alle nieuwe stukken geladen zijn, lopen en hun houding hebben ; dan ruilt alles in hetzelfde beeld. De aanvraag heeft een
         * poignee : wisselt de partner tijdens het laden, dan wordt hij ingetrokken en blijft er niets zweven.
         */
        enum class PieceState { None, Idle, Requested, Waking, Settling, Alive, Failed, GaveUp };

        struct Worn {
            const char*    m_Name = nullptr;
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;
            int            m_Missing = 0;       /* beelden achter elkaar niet te vinden (leftovers.hpp) */
        };

        struct Piece {
            std::uint32_t  m_Crc = 0;           /* wat de partner aan heeft */
            const char*    m_Name = nullptr;
            PieceState     m_State = PieceState::None;
            std::uint64_t  m_Since = 0;
            int            m_Failures = 0;
            coop::game::ActorHandle m_Handle {};
            bool           m_MayPause = false;  /* LOD-stand van m_Next voor het klaarzetten */
            Worn           m_Next {}, m_Shown {}, m_Spare {};
            std::uint64_t  m_SpareMs = 0;       /* sinds wanneer m_Spare klaarligt */
        };

        /* Statisch : het spel schrijft in de poignees tot de acteurs klaar zijn (game.hpp). */
        Piece s_Pieces[Slots];
        std::uint64_t s_Frames = 0;
        std::uint64_t s_PendingMs = 0;      /* sinds wanneer er stukken onderweg zijn, 0 : alles staat */
        std::uint64_t s_ChangedMs = 0;      /* laatste wissel van de partner */
        int s_Reused = 0;                   /* stukken van deze wissel die nog klaarlagen */
        int s_UnknownLogs = 0;

        /* Waarvoor de huid van het lijf nu goed staat : lijf en gedragen stukken, elk met zijn modellen en nummer. */
        struct Skin {
            std::uintptr_t m_Models[Slots + 1] = {};
            std::uint32_t  m_Ids[Slots + 1] = {};
            bool operator==(const Skin&) const = default;
        };
        Skin s_Skin;
        int s_SkinLogs = 0;

        constexpr std::uint64_t LoadTimeout = 600;
        constexpr std::uint64_t RetryAfter = 300;
        constexpr int MaxFailures = 3;
        constexpr std::uint64_t GiveUpRetry = 1800;  /* daarna nog een poging per minuut */
        /* Zo lang wachten stukken op elkaar, en een nieuwe pop op zijn kleren. Gemeten : een heel pak 0,5 tot 2 s in een echte
           speelsessie (30 beelden per seconde), 7 s op de testlaptop. Het spel laadt ze na elkaar, dus drie poppen duren drie keer zo lang. */
        std::uint64_t PatienceMs() { return coop::players::Many() ? 15000 : 8000; }
        constexpr std::uint64_t GatherMs = 1200;     /* de partner meldt een nieuw pak soms in twee keer (ScanEvery) ; niet nodig als alle drie de plekken al anders zijn */
        constexpr std::uint64_t SpareKeepMs = 60000; /* een uitgetrokken stuk, of dat van een pop die even weg is, blijft zo lang klaarliggen */
        constexpr std::uint64_t WakeFrames = 30;     /* een net gewekt acteur negeert soms de eerste reeks */
        constexpr std::uint64_t SettleFrames = 10;   /* langer dan het overvloeien (Morph 6-8) uit de gestrekte armen */
        /* Kleding zonder eigen reeksen (gear-map CGM2) : model_calc.cpp laat elk stuk het lijf volgen. Dan is er niets om op te wachten. */
        bool Follows() { return coop::config::g_GearFollows.load(std::memory_order_relaxed); }
        constexpr std::uint64_t FollowSettleFrames = 2;
        constexpr std::uint64_t FollowModelFrames = 150; /* wakker, maar zonder model om te koppelen */
        constexpr float SettleDepth = 30.0f;         /* zo diep onder de pop, zoals DressHideDepth */

        /* Weg ermee ; staat hij even niet in de lijst, dan ruimt leftovers hem alsnog op. */
        void Remove(int slot, Worn& w, bool deleteActor, const char* why) {
            if (w.m_Actor != 0) {
                if (deleteActor) {
                    if (!coop::leftovers::Is(w.m_Actor, w.m_Id, w.m_Name))
                        coop::leftovers::Add(w.m_Actor, w.m_Id, w.m_Name);
                    else if (coop::game::GetActorState(w.m_Actor) != 3)
                        coop::game::DeleteActor(w.m_Actor);
                }
                Logging.Log("[botw-coop] harnas van de partner : stuk %d (%s) %s", slot, w.m_Name, why);
            }
            w = Worn {};
        }

        /* Wat eraan komt afbreken, in welke stap ook. */
        void CancelNext(int slot, Piece& p, bool deleteActor, const char* why) {
            if (p.m_State == PieceState::Requested) {
                coop::game::CancelActorRequest(p.m_Handle);
                Logging.Log("[botw-coop] harnas van de partner : aanvraag van \"%s\" ingetrokken (stuk %d)", p.m_Name, slot);
            }
            Remove(slot, p.m_Next, deleteActor, why);
        }

        void Fail(int slot, Piece& p, const char* why) {
            p.m_Failures++;
            p.m_State = p.m_Failures >= MaxFailures ? PieceState::GaveUp : PieceState::Failed;
            p.m_Since = s_Frames;
            Logging.Log("[botw-coop] harnas van de partner : \"%s\" %s (mislukking %d/%d)", p.m_Name, why, p.m_Failures, MaxFailures);
            if (p.m_State == PieceState::GaveUp)
                Remove(slot, p.m_Shown, true, "verwijderd, het nieuwe komt niet");
        }

        /* Here : er mag op geschreven worden. Een acteur dat het spel zelf aan het wissen is, telt als weg. */
        coop::leftovers::Seen Look(Worn& w) {
            const auto seen = coop::leftovers::Check(w.m_Actor, w.m_Id, w.m_Missing, w.m_Name);
            return seen == coop::leftovers::Seen::Here && coop::game::GetActorState(w.m_Actor) == 3 ? coop::leftovers::Seen::Gone : seen;
        }

        bool Same(const Worn& w, const char* name) { return w.m_Actor != 0 && name != nullptr && std::strcmp(w.m_Name, name) == 0; }

        /* Niet meer gedragen : piepklein onder de grond bij onszelf klaarleggen, dan gaat terugwisselen meteen. Een per plek. */
        void Retire(int slot, Piece& p, const char* why) {
            if (p.m_Shown.m_Actor == 0)
                return;
            if (Look(p.m_Shown) == coop::leftovers::Seen::Gone) {
                Remove(slot, p.m_Shown, true, why);
                return;
            }
            Remove(slot, p.m_Spare, true, "weg, er ligt een nieuwer stuk klaar");
            Logging.Log("[botw-coop] harnas van de partner : stuk %d (%s) %s, blijft klaarliggen", slot, p.m_Shown.m_Name, why);
            p.m_Spare = p.m_Shown;
            p.m_SpareMs = coop::clock::NowMs();
            p.m_Shown = Worn {};
        }

        void KeepSpares(const float at[3], std::uint64_t now) {
            for (int s = 0; s < Slots; s++) {
                Piece& p = s_Pieces[s];
                if (p.m_Spare.m_Actor == 0)
                    continue;
                const auto seen = Look(p.m_Spare);
                if (seen == coop::leftovers::Seen::Gone || now - p.m_SpareMs > SpareKeepMs) {
                    Remove(s, p.m_Spare, true, seen == coop::leftovers::Seen::Gone ? "lag klaar, vernietigd door het spel" : "lag klaar, niet meer nodig");
                    continue;
                }
                if (seen != coop::leftovers::Seen::Here)
                    continue;
                float m[12] = {};
                for (int i = 0; i < 3; i++) {
                    m[i * 5] = 0.001f;
                    m[i * 4 + 3] = at[i] - (i == 1 ? SettleDepth : 0.0f);
                }
                coop::game::SetActorMtx(p.m_Spare.m_Actor, m);
            }
        }

        /* Kaal hoofd : het spel zet dan het haar (Armor_Default_Head) op Link, dat SlotOf niet meldt ; zonder was de partner kaal
           (proef mk1). constexpr moet : een static die pas bij de eerste aanroep berekend wordt, liet het spel vastlopen (NOTES 5.50). */
        std::uint32_t Wanted(int slot) {
            constexpr std::uint32_t DefaultHead = Crc32("Armor_Default_Head");
            const std::uint32_t want = g_Remote[slot].load();
            return slot == 0 && want == 0 ? DefaultHead : want;
        }

        void SetWanted(int s, Piece& p, std::uint32_t want) {
            CancelNext(s, p, true, "toch niet meer nodig");
            s_ChangedMs = coop::clock::NowMs();
            p.m_Crc = want;
            p.m_Name = want != 0 ? coop::config::GearActorFor(want) : nullptr;
            p.m_Failures = 0;
#if defined(COOP_TEST_REALARMOR) && defined(COOP_TEST_GEAR)
            /* Essai couleurs (NOTES 5.36) : la vraie piece du jeu au lieu de CoopGear_*. */
            {
                static const char* const real[Slots] = { COOP_TEST_GEAR_SET };
                if (want != 0)
                    p.m_Name = real[s];
            }
#endif
            if (want != 0 && p.m_Name == nullptr && s_UnknownLogs++ < 10)
                Logging.Log("[botw-coop] harnas van de partner : stuk %d onbekend (%08x), niet getoond", s, want);
            if (p.m_Name == nullptr)
                p.m_State = PieceState::None; /* wat hij nog aan heeft gaat mee in de ruil */
            else if (Same(p.m_Shown, p.m_Name)) /* het oude weer aangetrokken, of een verbeterd stuk met hetzelfde model : dat staat er nog */
                p.m_State = PieceState::Alive;
            else if (Same(p.m_Spare, p.m_Name) && Look(p.m_Spare) == coop::leftovers::Seen::Here) {
                p.m_Next = p.m_Spare;
                p.m_Spare = Worn {};
                p.m_MayPause = false;
                p.m_State = PieceState::Waking;
                p.m_Since = s_Frames;
                coop::warp_look::Dissolve(p.m_Next.m_Actor, 0.0f); /* kan opgelost zijn weggelegd */
                s_Reused++;
            } else
                p.m_State = PieceState::Idle;
        }

        bool Loading(const Piece& p) {
            return p.m_State == PieceState::Idle || (p.m_State == PieceState::Requested && coop::game::GetHandleStatus(p.m_Handle) != 2);
        }

        /* Aanvragen, opnieuw proberen en opgeven ; wekken gebeurt pas bij een pop die er staat (OnFramePuppet). */
        void Load(int s, Piece& p, const float pos[3], bool& requested, std::uint64_t now) {
            switch (p.m_State) {
                case PieceState::GaveUp: /* anders bleef hij bloot tot hij iets anders aantrok */
                    if (s_Frames - p.m_Since > GiveUpRetry)
                        p.m_State = PieceState::Idle;
                    break;

                case PieceState::Failed:
                    if (s_Frames - p.m_Since > RetryAfter)
                        p.m_State = PieceState::Idle;
                    break;

                case PieceState::Idle:
                    /* Une creation par image au plus. Een pop tegelijk : door elkaar aangevraagd waren alle poppen pas op het laatst klaar. */
                    if (requested || !coop::pops::TakeDressTurn(COOP_POP, now))
                        break;
                    requested = true;
                    Remove(s, p.m_Spare, true, "lag klaar, plaats voor het nieuwe");
                    p.m_Handle = coop::game::ActorHandle {};
                    if (coop::game::RequestCreateActor(p.m_Name, pos, p.m_Handle)) {
                        p.m_State = PieceState::Requested;
                        p.m_Since = s_Frames;
                        Logging.Log("[botw-coop] harnas van de partner : aanmaken van \"%s\" gevraagd (stuk %d)", p.m_Name, s);
                    } else
                        Fail(s, p, "geweigerd door het spel");
                    break;

                case PieceState::Requested: {
                    const int status = coop::game::GetHandleStatus(p.m_Handle);
                    if (p.m_Handle.m_Failed || status == 3 || status == 5 || (status != 2 && s_Frames - p.m_Since > LoadTimeout)) {
                        coop::game::CancelActorRequest(p.m_Handle);
                        Fail(s, p, "niet gemaakt");
                    }
                    break;
                }

                default:
                    break;
            }
        }

        void EndTurn() {
            for (const Piece& p : s_Pieces)
                if (Loading(p))
                    return;
            coop::pops::EndDressTurn(COOP_POP);
        }

    }

#ifdef COOP_TEST_GIVE
    namespace {
        /*
         * Essai seulement (sauvegardes de test sans equipement) : met des objets dans l'inventaire
         * ~20 s apres l'entree en jeu, par la fonction du jeu qui range un objet ramasse
         * (coop::game::AddInventoryItem).
         */
        bool s_Given = false;
        std::uint64_t s_ReadyFrames = 0;
        /* Essai : contenu de l'inventaire lu par coop::game::ReadPouch, dans le journal. */
        void LogPouch(const char* when) {
            static coop::game::PouchEntry items[64];
            const int n = coop::game::ReadPouch(items, 64);
            Logging.Log("[botw-coop] test inventaris (%s) : %d object(en) gelezen", when, n);
            for (int i = 0; i < n; i++)
                Logging.Log("[botw-coop]   %d: %s type=%d waarde=%d uitgerust=%d bonus=%x/%d", i, items[i].m_Name, items[i].m_Type,
                    items[i].m_Value, items[i].m_Equipped ? 1 : 0, items[i].m_Bonus.m_Flags, items[i].m_Bonus.m_Value);
        }

        void GiveTestItems() {
            if (s_Given || !coop::game::IsSupported() || !coop::game::IsWorldReady()) {
                s_ReadyFrames = 0;
                return;
            }
#ifndef COOP_TEST_GIVE_AFTER
#define COOP_TEST_GIVE_AFTER 600 /* images en jeu avant le don d'essai ; plus long : le temps de faire de la place */
#endif
            if (++s_ReadyFrames < COOP_TEST_GIVE_AFTER)
                return;
            s_Given = true;
            struct Item {
                const char* m_Name;
                int m_Count;
            };
            /* Pomme en premier : le dernier objet recu reste l'arc, le menu s'ouvre sur son onglet.
               Armure : la valeur est la teinture (1 = bleu, 0 = couleur d'origine ; NOTES 5.53). */
#ifndef COOP_TEST_DYE
#define COOP_TEST_DYE 1
#endif
            static const Item items[] = {
                { "Item_Fruit_A", 5 },
                { "Armor_001_Head", COOP_TEST_DYE }, { "Armor_001_Upper", COOP_TEST_DYE }, { "Armor_001_Lower", COOP_TEST_DYE },
                { "Weapon_Sword_001", 2000 }, { "Weapon_Shield_001", 2000 }, { "Weapon_Bow_001", 2000 },
#ifdef COOP_TEST_ARROWS
                { "NormalArrow", 30 },
#endif
            };
            for (const Item& it : items) {
                int before = -1, after = -1;
                coop::game::WeaponBonus bonus;
#ifdef COOP_TEST_BONUS
                /* Essai des bonus : l'epee recoit « Attaque + » (bit 1), valeur 10. */
                if (std::strcmp(it.m_Name, "Weapon_Sword_001") == 0)
                    bonus = { 1u, 10 };
#endif
                if (!coop::game::AddInventoryItem(it.m_Name, it.m_Count, before, after, &bonus)) {
                    Logging.Log("[botw-coop] test inventaris : beheerder niet gevonden");
                    return;
                }
                Logging.Log("[botw-coop] test inventaris : %s x%d (bonus %x/%d) -> objecten %d -> %d", it.m_Name, it.m_Count,
                    bonus.m_Flags, bonus.m_Value, before, after);
            }
            LogPouch("apres les objets d'essai");
        }
    }
#endif

#ifdef COOP_TEST_KIT
    namespace {
        /*
         * Runen en motor via de eigen download-scene van het spel (alleen testbouw COOP_TEST_KIT). Het startpakket
         * kan ze niet in de inventaris leggen (itemGet weigert het label CanGetCollectSet) en alleen de IsGet-vlaggen
         * zetten maakte ze niet bruikbaar. Daarom speelt het spel per item de gebeurtenis CoopRune<Rune_*>
         * (tools/build_rune_event.py : Demo_OpenItemDownloadDemo met dezelfde ItemType als Demo003_0, Demo032_0 en
         * Demo645_0, daarna de IsGet-vlag(gen)), een voor een, telkens als de speler vrij in de wereld staat.
         */
        struct Rune {
            const char* m_Entry; /* startpunt in CoopRune */
            const char* m_Flag;  /* vlag die de gebeurtenis aan het eind zet (controle in het journaal) */
        };
        constexpr Rune Runes[] = {
            { "Rune_RemoteBomb", "IsGet_Obj_RemoteBomb" }, { "Rune_Magnesis", "IsGet_Obj_Magnetglove" },
            { "Rune_Stasis", "IsGet_Obj_StopTimer" },      { "Rune_Cryonis", "IsGet_Obj_IceMaker" },
            { "Rune_Camera", "IsGet_Obj_Camera" },         { "Rune_Motorcycle", "IsGet_Obj_Motorcycle" },
        };
        constexpr int RuneCount = sizeof(Runes) / sizeof(Runes[0]);
        constexpr const char* RuneEvent = "CoopRune";
        constexpr const char* RunePack = "content:/Event/CoopRune.sbeventpack";

        constexpr int RuneIdleFrames = 90;     /* 3 s vrij in de wereld (geen gebeurtenis, geen laden) voor elke aanvraag */
        constexpr int RuneStartFrames = 300;   /* aanvaard maar na 10 s nog niet bezig : opnieuw proberen */
        constexpr int RuneEndFrames = 15;      /* een halve seconde zonder gebeurtenis = afgelopen */
        constexpr int RuneLongFrames = 1800;   /* na 60 s nog bezig : melden (vastgelopen ?) */
        constexpr int RuneMaxTries = 5;

        enum class RuneStep { Off, Waiting, Requested, Running, Done };
        RuneStep s_RuneStep = RuneStep::Off;
        int s_RuneIndex = 0, s_RuneFrames = 0, s_RuneTries = 0, s_RuneQuiet = 0, s_RuneGiven = 0;

        void StartRuneDownloads() {
            if (s_RuneStep != RuneStep::Off)
                return;
            if (!coop::game::ContentFileExists(RunePack)) {
                s_RuneStep = RuneStep::Done;
                Logging.Log("[botw-coop] runes : %s ontbreekt (tools/build_rune_event.py), geen download-scenes", RunePack);
                return;
            }
            s_RuneStep = RuneStep::Waiting;
            s_RuneIndex = s_RuneFrames = s_RuneTries = s_RuneQuiet = s_RuneGiven = 0;
            Logging.Log("[botw-coop] runes : %d download-scenes in de wachtrij (%s)", RuneCount, RuneEvent);
        }

        /* Volgend item, of klaar. */
        void NextRune() {
            s_RuneIndex++;
            s_RuneFrames = s_RuneTries = 0;
            s_RuneStep = s_RuneIndex < RuneCount ? RuneStep::Waiting : RuneStep::Done;
            if (s_RuneStep == RuneStep::Done) {
                Logging.Log("[botw-coop] runes : klaar, %d van de %d scenes gespeeld", s_RuneGiven, RuneCount);
                if (s_RuneGiven > 0)
                    coop::notify::Post(coop::config::Tr("Runen gedownload.", "Runes downloaded."));
            }
        }

        /* Aanvraag geweigerd of nooit gestart : later opnieuw, na RuneMaxTries overslaan. */
        void RetryRune(const char* why) {
            const Rune& r = Runes[s_RuneIndex];
            if (++s_RuneTries >= RuneMaxTries) {
                Logging.Log("[botw-coop] runes : %s %s, %d keer : overgeslagen", r.m_Entry, why, s_RuneTries);
                NextRune();
                return;
            }
            Logging.Log("[botw-coop] runes : %s %s (poging %d/%d), later opnieuw", r.m_Entry, why, s_RuneTries, RuneMaxTries);
            s_RuneStep = RuneStep::Waiting;
            s_RuneFrames = 0;
        }

        void RuneTick() {
            if (s_RuneStep == RuneStep::Off || s_RuneStep == RuneStep::Done)
                return;
            const bool ready = coop::game::IsWorldReady();
            const bool event = coop::cutscene::IsEventActive();
            s_RuneFrames++;
            const Rune& r = Runes[s_RuneIndex];
            switch (s_RuneStep) {
                case RuneStep::Waiting: {
                    if (!ready || event) {
                        s_RuneFrames = 0;
                        return;
                    }
                    if (s_RuneFrames < RuneIdleFrames)
                        return;
                    /* Motor (DLC 2) : zonder de vlag heeft dit spel de DLC niet, ItemType 5 zou niets kunnen tonen. */
                    const int flag = coop::flags::Query(Crc32(r.m_Flag));
                    if (flag == -1) {
                        Logging.Log("[botw-coop] runes : %s overgeslagen, vlag %s bestaat niet (DLC ontbreekt ?)", r.m_Entry, r.m_Flag);
                        NextRune();
                        return;
                    }
                    /* Al in bezit : het download-menu wacht dan op een nieuw vakje dat nooit komt en blijft open
                       (speltest 21-12-2026, vastgelopen). Overslaan. */
                    if (flag >= 0 && (flag & 1) != 0) {
                        Logging.Log("[botw-coop] runes : %s overgeslagen, %s staat al aan", r.m_Entry, r.m_Flag);
                        NextRune();
                        return;
                    }
                    const bool ok = coop::game::CallEvent(RuneEvent, r.m_Entry);
                    Logging.Log("[botw-coop] runes : %s / %s gevraagd -> %s (vlag %s was %d)", RuneEvent, r.m_Entry,
                        ok ? "aanvaard" : "geweigerd", r.m_Flag, flag);
                    if (!ok) {
                        RetryRune("geweigerd");
                        return;
                    }
                    s_RuneStep = RuneStep::Requested;
                    s_RuneFrames = 0;
                    return;
                }
                case RuneStep::Requested:
                    if (event) {
                        Logging.Log("[botw-coop] runes : %s loopt (na %d beelden)", r.m_Entry, s_RuneFrames);
                        s_RuneStep = RuneStep::Running;
                        s_RuneFrames = s_RuneQuiet = 0;
                    } else if (s_RuneFrames > RuneStartFrames) {
                        RetryRune("na 10 s nog niet gestart");
                    }
                    return;
                case RuneStep::Running:
                    if (s_RuneFrames == RuneLongFrames)
                        Logging.Log("[botw-coop] runes : %s loopt al 60 s (vastgelopen ? gebeurtenis %s)", r.m_Entry, RuneEvent);
                    if (event || !ready) {
                        s_RuneQuiet = 0;
                        return;
                    }
                    if (++s_RuneQuiet < RuneEndFrames)
                        return;
                    s_RuneGiven++;
                    Logging.Log("[botw-coop] runes : %s afgelopen na %d beelden, vlag %s = %d", r.m_Entry, s_RuneFrames,
                        r.m_Flag, coop::flags::Query(Crc32(r.m_Flag)));
                    NextRune();
                    return;
                default:
                    return;
            }
        }
    }
#endif

    namespace {
        /*
         * Startpakket (starter_kit=1 in botw-coop.txt, vinkje in de launcher ; altijd in de testbouw COOP_TEST_KIT) :
         * feeen, Meesterzwaard, Hyliaans schild en uitrusting, boog en alle pijlen, paraglider, runen, de vier
         * kampioenkrachten, de motor, 30 harten en 3 staminawielen. Eenmalig per save : niet als MaxHartValue al
         * 120 is (dat zet het pakket zelf). Wapens : duurzaamheid x 100 ; kleding : 0 = oorspronkelijke kleur.
         */
        bool s_KitDone = false;
        std::uint64_t s_KitFrames = 0;
        int s_FillFrames = 0;

        /* Na het zetten van MaxHartValue het leven vullen zodra het spel het nieuwe maximum gebruikt. */
        int s_PrevMax = -1;
        int s_VitalsTries = 0; /* 0 : niets te doen ; anders aantal beelden sinds het startpakket */

        void VitalsTick() {
            if (s_VitalsTries <= 0 || !coop::game::IsWorldReady())
                return;
            /* Elke halve seconde proberen, een minuut lang. */
            if (s_VitalsTries++ % 15 != 0)
                return;
            if (coop::game::SetPlayerVitals(120, 3000.0f)) {
                s_VitalsTries = 0;
                return;
            }
            if (s_VitalsTries > 1800) {
                s_VitalsTries = 0;
                Logging.Log("[botw-coop] startpakket : harten en stamina niet direct gezet");
                coop::notify::Post(coop::config::Tr("Sla op en laad opnieuw voor 30 harten.", "Save and reload for 30 hearts."));
            }
        }
        int s_WatchFrames = 0;

        void FillLife() {
            /* De geleende hartjes van een minigame : terug naar meer is geen startpakket (dan was wie half leven had ineens vol). */
            if (coop::minigame_guard::Isolated()) {
                s_PrevMax = -1;
                s_FillFrames = 0;
                return;
            }
            /* Na het startpakket : de 30 harten komen pas na opslaan en laden. Wordt het maximum in deze sessie
               groter (laden), dan worden ze een keer helemaal gevuld (20-12-2026 : er waren er maar 3 vol). */
            if (s_KitDone && s_FillFrames <= 0 && ++s_WatchFrames % 30 == 0) {
                int life = 0, maxLife = 0;
                std::uintptr_t lifePtr = 0;
                if (coop::game::IsWorldReady() && coop::game::GetPlayerLife(life, maxLife, lifePtr)) {
                    if (s_PrevMax > 0 && maxLife > s_PrevMax && life < maxLife) {
                        s_FillFrames = 300;
                        Logging.Log("[botw-coop] startpakket : meer harten (%d -> %d), vullen", s_PrevMax, maxLife);
                    }
                    s_PrevMax = maxLife;
                }
            }
            if (s_FillFrames <= 0)
                return;
            s_FillFrames--;
            int life = 0, maxLife = 0;
            std::uintptr_t lifePtr = 0;
            if (!coop::game::GetPlayerLife(life, maxLife, lifePtr) || lifePtr == 0)
                return;
            if (maxLife > s_PrevMax)
                s_PrevMax = maxLife;
            if (life < maxLife) {
                const std::int32_t full = maxLife;
                std::memcpy(reinterpret_cast<void*>(lifePtr), &full, 4);
                /* Een keer vullen is genoeg : daarna niet meer, anders draaide een klap in de eerste seconden na het
                   laden terug (speltest 21-12-2026, bij 8 beelden/s duurde het venster ruim 30 s). */
                s_FillFrames = 0;
                Logging.Log("[botw-coop] startpakket : leven gevuld %d -> %d", life, maxLife);
                return;
            }
            if (s_FillFrames % 600 == 0)
                Logging.Log("[botw-coop] startpakket : leven %d/%d", life, maxLife);
        }

        /*
         * Runen zonder gekozen rune : het startpakket zet alleen de vlaggen "heeft hem", en dan opent het runemenu nooit (27-12-2026). In het
         * gewone spel kiest de download-scene er een. Ook goed voor een save die al zo is : drie seconden rust, dan de eerste kiezen.
         */
        int s_NoRuneFrames = 0;

        void RuneChoiceTick() {
            if (!coop::game::IsSupported() || !coop::game::IsWorldReady() || coop::cutscene::IsEventActive() || coop::minigame_guard::Isolated()
                || coop::game::PauseReasons() != 0 || coop::game::SelectedRune() != -1) {
                s_NoRuneFrames = 0;
                return;
            }
            if (++s_NoRuneFrames < 90)
                return;
            s_NoRuneFrames = 0;
            const int rune = coop::game::SelectFirstRune();
            if (rune >= 0)
                Logging.Log("[botw-coop] runes : er was geen rune gekozen, nu nr.%d (anders gaat het menu niet open)", rune);
        }

        void GiveStarterKit() {
#ifdef COOP_TEST_KIT
            constexpr bool Enabled = true, OncePerSave = false;
#else
            const bool Enabled = coop::config::g_StarterKit;
            constexpr bool OncePerSave = true;
#endif
            if (!Enabled || s_KitDone)
                return;
            /* Tijdelijke tas (Eventide, Proef van het Zwaard) : wat er dan in komt is na afloop weg, en het pakket komt maar een keer. */
            if (!coop::game::IsSupported() || !coop::game::IsWorldReady() || coop::game::IsPouchTemporary()) {
                s_KitFrames = 0;
                return;
            }
            if (++s_KitFrames < 300)
                return;
            s_KitDone = true;
            std::int32_t hearts = 0;
            if (OncePerSave && coop::flags::ReadSavedS32(Crc32("MaxHartValue"), hearts) && hearts >= 120) {
                Logging.Log("[botw-coop] startpakket : deze save heeft het al (MaxHartValue %d), niets gegeven", hearts);
                return;
            }
            struct Item {
                const char* m_Name;
                int m_Count;
            };
            static const Item items[] = {
                { "Animal_Insect_F", 999 }, { "NormalArrow", 300 },
                { "Armor_098_Head", 0 }, { "Armor_098_Upper", 0 }, { "Armor_098_Lower", 0 },
                { "Weapon_Sword_018", 6000 }, { "Weapon_Shield_030", 80000 }, { "Weapon_Bow_032", 6000 },
                { "FireArrow", 200 }, { "IceArrow", 200 }, { "ElectricArrow", 200 }, { "BombArrow_A", 200 },
                { "AncientArrow", 100 }, { "Weapon_Sword_070", 18800 }, { "PlayerStole2", 1 },
                { "Obj_HeroSoul_Rito", 1 }, { "Obj_HeroSoul_Zora", 1 }, { "Obj_HeroSoul_Goron", 1 }, { "Obj_HeroSoul_Gerudo", 1 },
                { "Obj_DRStone_Get", 1 },
                /* Runen en motor niet hier : itemGet weigert ze (label CanGetCollectSet), zie ApplyStarterKitFlags en
                   (testbouw) RuneTick. */
            };
            const bool flagsOk = coop::flags::ApplyStarterKitFlags();
            /* 30 harten en 3 staminawielen meteen, zoals een Godinnenbeeld (geen laden meer nodig) : in VitalsTick,
               zodra PlayerInfo Link heeft (tijdens het laden nog niet, test 20-12-2026). */
            s_VitalsTries = 1;
            Logging.Log("[botw-coop] startpakket : vlaggen %s", flagsOk ? "toegepast" : "niet toegepast");
            s_FillFrames = 1800; /* een minuut lang */
            for (const Item& it : items) {
                int before = -1, after = -1;
                coop::game::WeaponBonus bonus;
                if (!coop::game::AddInventoryItem(it.m_Name, it.m_Count, before, after, &bonus)) {
                    Logging.Log("[botw-coop] startpakket : inventaris niet gevonden");
                    return;
                }
                Logging.Log("[botw-coop] startpakket : %s x%d -> objecten %d -> %d", it.m_Name, it.m_Count, before, after);
            }
            coop::notify::Post(coop::config::Tr("Startpakket ontvangen.", "Starter kit received."));
#ifdef COOP_TEST_KIT
            /* Runen en motor : daarna, met de download-scene van het spel (RuneTick). */
            StartRuneDownloads();
#endif
        }
    }

    /*
     * Het spel bewaart de gegevens van elke soort acteur die het ooit laadde in een vak van 3 MB ("TmpActorParamMgr", gemaakt
     * op main+0x14c254c) en maakt dat nooit leeg. Elk ander kledingstuk van een speler is er een bij : na ongeveer 40 zit het
     * vol en sluit het spel (gevonden door BOTW-COOP-PC). Met 8 MB passen er honderden in. Niet nog groter : wat hier heen
     * gaat, mist de wereld (bij hen liep het laden in de open wereld vast met 24 MB).
     */
    void Install() {
        constexpr std::uintptr_t SizeSite = 0x14c2530;
        constexpr std::uint32_t Size3Mb = 0x52A00600, Size8Mb = 0x52A01000; /* mov w0, #0x300000 ; mov w0, #0x800000 */
        const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
        if (*reinterpret_cast<const std::uint32_t*>(base + SizeSite) != Size3Mb) {
            Logging.Log("[botw-coop] uitrusting : vak voor acteurgegevens niet vergroot (andere code)");
            return;
        }
        exl::patch::CodePatcher patcher(SizeSite);
        patcher.Write<std::uint32_t>(Size8Mb);
        Logging.Log("[botw-coop] uitrusting : vak voor acteurgegevens 3 -> 8 MB");
    }

    void OnFrameLocal() {
#ifdef COOP_TEST_GIVE
        GiveTestItems();
#endif
        GiveStarterKit();
        RuneChoiceTick();
#ifdef COOP_TEST_KIT
        RuneTick();
#endif
        VitalsTick();
        FillLife();
        if (++s_LocalFrames % ScanEvery != 0)
            return;
        coop::game::PlayerState st;
        if (!coop::game::IsWorldReady() || !coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
            return;
        ScanCtx ctx {};
        std::memcpy(ctx.m_Pos, st.m_Pos, sizeof(ctx.m_Pos));
        coop::game::ForEachNamedActor([](const char* name) { return SlotOf(name) >= 0; }, ScanActor, &ctx);

#ifdef COOP_TEST_GEAR
        /* Essai d'affichage (avec COOP_TEST_SPAWN) : le pantin de test porte une tenue choisie a la
           compilation, quelle que soit celle du joueur local. Defaut : tenue hylienne. */
        {
            static const char* const set[Slots] = { COOP_TEST_GEAR_SET };
            for (int s = 0; s < Slots; s++)
                g_Remote[s].store(set[s] != nullptr && set[s][0] != '\0' ? Crc32(set[s]) : 0u);
        }
#endif

#ifdef COOP_TEST_WEAR
        /* Essai a deux instances (sauvegardes de test sans armure) : chaque joueur annonce une
           tenue fixe, differente selon son numero (J1 tenue 001, J2 tenue 005). Le releve reel
           ci-dessus est remplace. */
        if (coop::session::g_LocalId == 1 || coop::session::g_LocalId == 2) {
            static const char* const sets[2][Slots] = {
                { "Armor_001_Head", "Armor_001_Upper", "Armor_001_Lower" },
                { "Armor_005_Head", "Armor_005_Upper", "Armor_005_Lower" },
            };
            for (int s = 0; s < Slots; s++) {
                const char* name = sets[coop::session::g_LocalId - 1][s];
                ctx.m_Found[s] = Crc32(name);
                std::strncpy(ctx.m_Names[s], name, sizeof(ctx.m_Names[s]) - 1);
            }
        }
#endif

        /* Teinture : valeur de la piece equipee dans l'inventaire (1 a 15 ; 0 = couleur d'origine, essai dy1,
           NOTES 5.53). Une piece teinte est annoncee sous le CRC32 de "<piece>.<kk>", le nom de ses icones,
           si notre table la connait (tools/build_puppet.py) ; sinon sous celui de la piece. */
        if (ctx.m_Found[0] != 0 || ctx.m_Found[1] != 0 || ctx.m_Found[2] != 0) {
            static coop::game::PouchEntry armor[128];   /* het spel bewaart er hoogstens 100 */
            const int n = coop::game::ReadPouch(armor, 128, (1u << 4) | (1u << 5) | (1u << 6));
            for (int s = 0; s < Slots; s++) {
                if (ctx.m_Found[s] == 0)
                    continue;
                /* Capuche relevee : l'acteur porte s'appelle "<piece>_B" (essai dy1 : Armor_001_Head_B porte,
                   Armor_001_Head dans l'inventaire). */
                std::size_t len = strnlen(ctx.m_Names[s], sizeof(ctx.m_Names[s]));
                if (len > 2 && std::strcmp(ctx.m_Names[s] + len - 2, "_B") == 0)
                    len -= 2;
                for (int i = 0; i < n; i++) {
                    if (!armor[i].m_Equipped || std::strncmp(armor[i].m_Name, ctx.m_Names[s], len) != 0 || armor[i].m_Name[len] != '\0')
                        continue;
                    if (armor[i].m_Value >= 1 && armor[i].m_Value <= 15) {
                        char key[sizeof(ctx.m_Names[s])];
                        const int len = std::snprintf(key, sizeof(key), "%s.%02d", ctx.m_Names[s], armor[i].m_Value);
                        const std::uint32_t dyed = Crc32(key);
                        if (len > 0 && len < static_cast<int>(sizeof(key)) && coop::config::GearActorFor(dyed) != nullptr) {
                            ctx.m_Found[s] = dyed;
                            std::memcpy(ctx.m_Names[s], key, sizeof(key));
                        }
                    }
                    break;
                }
            }
        }

        bool changed = false;
        for (int s = 0; s < Slots; s++) {
            if (ctx.m_Found[s] == s_Worn[s]) {
                s_OffSince[s] = 0;
                continue;
            }
            if (ctx.m_Found[s] == 0) {
                /* Piece disparue : on attend qu'elle le reste (chargement de zone, teleportation). */
                if (s_OffSince[s] == 0)
                    s_OffSince[s] = s_LocalFrames;
                if (s_LocalFrames - s_OffSince[s] < OffSettle)
                    continue;
            }
            s_OffSince[s] = 0;
            s_Worn[s] = ctx.m_Found[s];
            g_Local[s].store(s_Worn[s]);
#if defined(COOP_TEST_SPAWN) && !defined(COOP_TEST_GEAR)
            /* Essai sans partenaire : le pantin de test porte l'armure du joueur local. */
            g_Remote[s].store(s_Worn[s]);
#endif
            changed = true;
        }
        if (changed && s_LocalLogs++ < 40)
            Logging.Log("[botw-coop] harnas : gedragen %s (%08x) / %s (%08x) / %s (%08x)",
                s_Worn[0] ? ctx.m_Names[0] : "-", s_Worn[0], s_Worn[1] ? ctx.m_Names[1] : "-", s_Worn[1],
                s_Worn[2] ? ctx.m_Names[2] : "-", s_Worn[2]);
    }

    namespace {
        /* Het lijf van de pop is de blote Link. Het spel verbergt bij Link zelf de huid onder zijn kleren ; zonder dat steekt een voet of
           onderbeen door de laars zodra die niet precies gelijk loopt. */
        void CoverSkin(std::uintptr_t puppet) {
            Skin now;
            now.m_Models[Slots] = coop::game::ModelsOf(puppet);
            if (now.m_Models[Slots] == 0)
                return;
            now.m_Ids[Slots] = coop::game::GetActorId(puppet);
            for (int s = 0; s < Slots; s++) {
                const Worn& w = s_Pieces[s].m_Shown;
                if (w.m_Actor == 0)
                    continue;
                if (w.m_Missing != 0)
                    return; /* even niet te vinden : laten zoals het is */
                /* Vangnet : huid pas weg als de kleren echt te zien zijn (26-12 : anders zweeft alleen het hoofd). */
                now.m_Models[s] = Follows() && !coop::model_calc::Fits(COOP_POP, s, w.m_Actor) ? 0 : coop::game::ModelsOf(w.m_Actor);
                now.m_Ids[s] = now.m_Models[s] != 0 ? w.m_Id : 0;
            }
            if (now == s_Skin)
                return;
            s_Skin = now;
            coop::game::ShowSkin(now.m_Models[Slots], 0, true);
            for (int s = 0; s < Slots; s++)
                if (now.m_Models[s] != 0)
                    coop::game::ShowSkin(now.m_Models[Slots], now.m_Models[s], false);
            if (s_SkinLogs++ < 20)
                Logging.Log("[botw-coop] harnas van de partner : huid onder de kleren verborgen (hoofd %d, romp %d, benen %d)",
                    now.m_Models[0] != 0, now.m_Models[1] != 0, now.m_Models[2] != 0);
        }
    }

    bool OnFramePuppet(std::uintptr_t puppet, const float mtx[12], const char* sequence, bool restart, const char* joinWith) {
        using coop::leftovers::Seen;
        s_Frames++;
        const std::uint64_t now = coop::clock::NowMs();
        const float pos[3] = { mtx[3], mtx[7], mtx[11] };
        float below[12];
        std::memcpy(below, mtx, sizeof(below));
        below[7] -= SettleDepth;
        bool requestedThisFrame = false, waking = false, join = false;

        for (int s = 0; s < Slots; s++) {
            Piece& p = s_Pieces[s];
            if (const std::uint32_t want = Wanted(s); want != p.m_Crc)
                SetWanted(s, p, want);

            if (p.m_Shown.m_Actor != 0) {
                const Seen seen = Look(p.m_Shown);
                if (seen == Seen::Here)
                    coop::game::SetActorMtx(p.m_Shown.m_Actor, mtx);
                else if (seen == Seen::Gone) {
                    Remove(s, p.m_Shown, true, "vernietigd door het spel, wordt zo nodig opnieuw gemaakt");
                    if (p.m_State == PieceState::Alive)
                        p.m_State = PieceState::Idle;
                }
            }
        }

        KeepSpares(pos, now);
        for (int s = 0; s < Slots; s++)
            Load(s, s_Pieces[s], pos, requestedThisFrame, now);
        EndTurn();

        /* Alles of niets : niemand ruilt zolang er nog een stuk onderweg is, tot het geduld op is. */
        bool loading = false, pending = false;
        for (const Piece& p : s_Pieces) {
            loading |= Loading(p) || p.m_State == PieceState::Failed;
            pending |= p.m_State == PieceState::None ? p.m_Shown.m_Actor != 0 : p.m_State != PieceState::Alive && p.m_State != PieceState::GaveUp;
        }
        if (!pending)
            s_PendingMs = 0;
        else if (s_PendingMs == 0)
            s_PendingMs = now;
        const bool patient = s_PendingMs != 0 && now - s_PendingMs < PatienceMs();

        for (int s = 0; s < Slots; s++) {
            Piece& p = s_Pieces[s];
            switch (p.m_State) {
                case PieceState::Requested: {
                    /* Klaar, maar slaapt nog : een heel pak tegelijk wekken, dan is er een ruil en een herstart in plaats van drie. */
                    if (coop::game::GetHandleStatus(p.m_Handle) != 2 || (loading && patient))
                        break;
                    const std::uintptr_t actor = coop::game::ReleaseAndWakeActor(p.m_Handle);
                    if (actor == 0) {
                        coop::game::CancelActorRequest(p.m_Handle);
                        Fail(s, p, "niet wakker te krijgen");
                        break;
                    }
                    coop::leftovers::Forget(actor);
                    p.m_Next = Worn { p.m_Name, actor, coop::game::GetActorId(actor), 0 };
                    p.m_MayPause = false;
                    p.m_State = PieceState::Waking;
                    coop::game::SetActorMtx(actor, below);
                    Logging.Log("[botw-coop] harnas van de partner : \"%s\" GEMAAKT na %lu frames (stuk %d)", p.m_Name, s_Frames - p.m_Since, s);
                    p.m_Since = s_Frames;
                    waking = true;
                    break;
                }

                /* Onder de grond, buiten beeld : daar zou het spel de animatie stilzetten, vandaar KeepCalculating. */
                case PieceState::Waking:
                case PieceState::Settling: {
                    const Seen seen = Look(p.m_Next);
                    if (seen == Seen::Gone) {
                        Remove(s, p.m_Next, true, "vernietigd door het spel voor hij te zien was");
                        Fail(s, p, "weg voor hij te zien was");
                        break;
                    }
                    if (seen == Seen::Wait) {
                        waking = true;
                        break;
                    }
                    const std::uintptr_t actor = p.m_Next.m_Actor;
                    coop::game::KeepCalculating(actor, &p.m_MayPause);
                    coop::game::SetActorMtx(actor, below);
                    if (Follows()) {
                        if (p.m_State == PieceState::Waking && (coop::game::GetActorState(actor) != 1 || coop::game::ModelsOf(actor) == 0)) {
                            if (s_Frames - p.m_Since > FollowModelFrames) {
                                Remove(s, p.m_Next, true, "heeft geen model om het lijf te volgen");
                                Fail(s, p, "zonder model");
                            } else
                                waking = true;
                        }
                        break;
                    }
                    if (p.m_State == PieceState::Waking && sequence != nullptr && s_Frames - p.m_Since < WakeFrames
                        && std::strcmp(coop::anim_state::RunningOn(actor), sequence) != 0) {
                        if ((s_Frames - p.m_Since) % 5 == 1)
                            coop::game::PlayActorSequence(actor, sequence);
                        waking = true;
                    }
                    break;
                }

                default:
                    break;
            }
        }

        /* Alles wat gewekt is luistert : lijf, oude en nieuwe stukken beginnen samen opnieuw, de nieuwe nog onder de grond. */
        if (!waking)
            for (Piece& p : s_Pieces)
                if (p.m_State == PieceState::Waking) {
                    p.m_State = PieceState::Settling;
                    p.m_Since = s_Frames;
                    join = !Follows();
                }

        /* De ruil, alle stukken in hetzelfde beeld. Het oude gaat pas weg nadat het nieuwe er staat : liever een beeld dubbel dan bloot. */
        const std::uint64_t settle = Follows() ? FollowSettleFrames : SettleFrames;
        bool swap = pending && !(loading && patient), dressed = false, whole = true;
        for (const Piece& p : s_Pieces) {
            swap &= p.m_State != PieceState::Waking
                && (p.m_State != PieceState::Settling || (p.m_Next.m_Missing == 0 && s_Frames - p.m_Since >= settle));
            dressed |= p.m_Shown.m_Actor != 0;
            whole &= p.m_State == PieceState::Settling || (p.m_State == PieceState::None && p.m_Shown.m_Actor != 0);
        }
        if (dressed && !whole && patient && now - s_ChangedMs < GatherMs)
            swap = false;
        int pieces = 0;
        for (int s = 0; swap && s < Slots; s++) {
            Piece& p = s_Pieces[s];
            if (p.m_State == PieceState::None && p.m_Shown.m_Actor != 0) {
                Retire(s, p, "uitgetrokken");
                pieces++;
            }
            if (p.m_State != PieceState::Settling)
                continue;
            coop::game::SetActorMtx(p.m_Next.m_Actor, mtx);
            if (p.m_MayPause)
                coop::game::AllowPause(p.m_Next.m_Actor);
            Retire(s, p, "vervangen");
            p.m_Shown = p.m_Next;
            p.m_Next = Worn {};
            p.m_State = PieceState::Alive;
            p.m_Failures = 0;
            pieces++;
            Logging.Log("[botw-coop] harnas van de partner : \"%s\" zichtbaar (stuk %d)", p.m_Name, s);
        }
        if (pieces != 0) {
            Logging.Log("[botw-coop] harnas van de partner : %d stukken in een beeld gewisseld, %lu ms na de wissel (%d lagen klaar)%s", pieces,
                now - s_ChangedMs, s_Reused, loading ? ", NIET COMPLEET : geduld op" : "");
            s_Reused = 0;
        }

        CoverSkin(puppet);

        if (Follows()) {
            std::uintptr_t worn[Slots];
            for (int s = 0; s < Slots; s++)
                worn[s] = s_Pieces[s].m_Shown.m_Missing == 0 ? s_Pieces[s].m_Shown.m_Actor : 0;
            coop::model_calc::Follow(COOP_POP, puppet, worn);
            return false;
        }

        /* Corps et pieces repartent ensemble : meme sequence lancee a la meme image. */
        if (join)
            sequence = joinWith;
        if ((restart || join) && sequence != nullptr)
            for (const Piece& p : s_Pieces)
                for (const Worn* w : { &p.m_Shown, &p.m_Next })
                    if (w->m_Actor != 0 && w->m_Missing == 0)
                        coop::game::PlayActorSequence(w->m_Actor, sequence);
        return join;
    }

    void Prepare(const float at[3], bool load) {
        s_Frames++;
        const std::uint64_t now = coop::clock::NowMs();
        KeepSpares(at, now);
        const float pos[3] = { at[0], at[1] - SettleDepth, at[2] };
        bool requested = false;
        for (int s = 0; s < Slots; s++) {
            Piece& p = s_Pieces[s];
            const std::uint32_t want = load ? Wanted(s) : 0;
            /* Ligt het stuk er nog, dan pakt OnFramePuppet het zodra de pop er staat. */
            if (want == 0 || Same(p.m_Spare, coop::config::GearActorFor(want))) {
                if (p.m_Crc != 0) {
                    CancelNext(s, p, true, "toch niet meer nodig");
                    p.m_Crc = 0;
                    p.m_State = PieceState::None;
                }
                continue;
            }
            if (want != p.m_Crc)
                SetWanted(s, p, want);
            Load(s, p, pos, requested, now);
        }
        EndTurn();
    }

    bool LostPatience(std::uint64_t sinceMs) { return coop::clock::NowMs() - sinceMs >= PatienceMs(); }

    bool Dressed() {
        for (int s = 0; s < Slots; s++) {
            const Piece& p = s_Pieces[s];
            if (p.m_Shown.m_Actor != 0)
                continue;       /* bij het wisselen houdt hij het oude aan */
            if (Wanted(s) != p.m_Crc || (p.m_State != PieceState::None && p.m_State != PieceState::GaveUp))
                return false;
        }
        return true;
    }

    void SetDissolve(float level) {
        /* Terwijl de pop oplost kijkt Update niet meer of het spel een kledingstuk intussen zelf opruimde. */
        for (const Piece& p : s_Pieces)
            if (coop::game::IsActorListed(p.m_Shown.m_Actor))
                coop::warp_look::Dissolve(p.m_Shown.m_Actor, level);
    }

    void RemoveAll(bool deleteActors, bool keep) {
        coop::model_calc::Stop(COOP_POP);
        for (int s = 0; s < Slots; s++) {
            Piece& p = s_Pieces[s];
            const char* const why = deleteActors ? "weggehaald" : "vergeten";
            CancelNext(s, p, deleteActors, why);
            if (keep)
                Retire(s, p, "van een pop die weg is");
            else {
                Remove(s, p.m_Shown, deleteActors, why);
                Remove(s, p.m_Spare, deleteActors, why);
            }
            const Worn spare = p.m_Spare;
            const std::uint64_t since = p.m_SpareMs;
            p = Piece {};
            p.m_Spare = spare;
            p.m_SpareMs = since;
        }
        s_Skin = {};
        s_PendingMs = 0;
        s_Reused = 0;
        coop::pops::EndDressTurn(COOP_POP);
    }

}
