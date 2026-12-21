#include "gear.hpp"
#include "cutscene.hpp"
#include "flags.hpp"
#include "notify.hpp"

#include "config.hpp"
#include "game.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <cstdio>
#include <cstring>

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

        enum class PieceState { None, Idle, Requested, Alive, Failed, GaveUp };

        struct Piece {
            std::uint32_t  m_Crc = 0;
            const char*    m_Name = nullptr;
            PieceState     m_State = PieceState::None;
            std::uintptr_t m_Actor = 0;
            std::uint64_t  m_Since = 0;
            float          m_RequestPos[3] = {};
            int            m_Failures = 0;
        };

        Piece s_Pieces[Slots];
        std::uint64_t s_Frames = 0;
        int s_UnknownLogs = 0;

        constexpr std::uint64_t FindTimeout = 600; /* images sans trouver l'acteur demande */
        constexpr std::uint64_t RetryAfter = 300;
        constexpr int MaxFailures = 3;

        struct ListedCtx {
            std::uintptr_t m_Actors[Slots];
            bool m_Listed[Slots];
        };

        bool CheckListed(const coop::game::ActorInfo& info, void* user) {
            auto& ctx = *static_cast<ListedCtx*>(user);
            for (int s = 0; s < Slots; s++)
                if (ctx.m_Actors[s] != 0 && ctx.m_Actors[s] == info.m_Actor)
                    ctx.m_Listed[s] = true;
            return false;
        }

        /* Une seule traversee de la liste pour les trois pieces. */
        void RefreshListed(bool listed[Slots]) {
            ListedCtx ctx {};
            for (int s = 0; s < Slots; s++)
                ctx.m_Actors[s] = s_Pieces[s].m_Actor;
            coop::game::ForEachListedActor(CheckListed, &ctx);
            for (int s = 0; s < Slots; s++)
                listed[s] = ctx.m_Listed[s] && coop::game::GetActorState(s_Pieces[s].m_Actor) != 3;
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

        void GiveStarterKit() {
#ifdef COOP_TEST_KIT
            constexpr bool Enabled = true, OncePerSave = false;
#else
            const bool Enabled = coop::config::g_StarterKit;
            constexpr bool OncePerSave = true;
#endif
            if (!Enabled || s_KitDone)
                return;
            if (!coop::game::IsSupported() || !coop::game::IsWorldReady()) {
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

    void OnFrameLocal() {
#ifdef COOP_TEST_GIVE
        GiveTestItems();
#endif
        GiveStarterKit();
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
        coop::game::ForEachListedActor(ScanActor, &ctx);

#ifdef COOP_TEST_GEAR
        /* Essai d'affichage (avec COOP_TEST_SPAWN) : le pantin de test porte une tenue choisie a la
           compilation, quelle que soit celle du joueur local. Defaut : tenue hylienne. */
#ifndef COOP_TEST_GEAR_SET
#define COOP_TEST_GEAR_SET "Armor_001_Head", "Armor_001_Upper", "Armor_001_Lower"
#endif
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
            static coop::game::PouchEntry armor[64];
            const int n = coop::game::ReadPouch(armor, 64, (1u << 4) | (1u << 5) | (1u << 6));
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

    bool OnFramePuppet(std::uintptr_t puppet, const float mtx[12], const char* sequence, bool restart) {
        (void)puppet;
        s_Frames++;
        bool listed[Slots];
        RefreshListed(listed);
        const float pos[3] = { mtx[3], mtx[7], mtx[11] };
        bool appeared = false;
        bool requestedThisFrame = false;

        for (int s = 0; s < Slots; s++) {
            Piece& p = s_Pieces[s];
            if (p.m_Actor != 0 && !listed[s]) {
                Logging.Log("[botw-coop] harnas van de partner : stuk %d (%s) vernietigd door het spel, wordt opnieuw gemaakt", s, p.m_Name);
                p.m_Actor = 0;
                p.m_State = PieceState::Idle;
            }

            /* Tete nue : le jeu pose alors sur Link la piece Armor_Default_Head (les cheveux), que SlotOf ecarte
               du releve local ; sans elle, le partenaire etait chauve (essai mk1). constexpr obligatoire : une
               variable static calculee au premier appel figeait le jeu (essais go2, ch1, ch2, ch4, NOTES 5.50). */
            static constexpr std::uint32_t DefaultHead = Crc32("Armor_Default_Head");
            std::uint32_t want = g_Remote[s].load();
            if (s == 0 && want == 0)
                want = DefaultHead;
            if (want != p.m_Crc) {
                if (p.m_Actor != 0) {
                    coop::game::DeleteActor(p.m_Actor);
                    Logging.Log("[botw-coop] harnas van de partner : stuk %d (%s) verwijderd", s, p.m_Name);
                }
                p = Piece {};
                p.m_Crc = want;
                p.m_Name = want != 0 ? coop::config::GearActorFor(want) : nullptr;
#if defined(COOP_TEST_REALARMOR) && defined(COOP_TEST_GEAR)
                /* Essai couleurs (NOTES 5.36) : la vraie piece du jeu au lieu de CoopGear_*. */
                {
                    static const char* const real[Slots] = { COOP_TEST_GEAR_SET };
                    if (want != 0)
                        p.m_Name = real[s];
                }
#endif
                p.m_State = p.m_Name != nullptr ? PieceState::Idle : PieceState::None;
                if (want != 0 && p.m_Name == nullptr && s_UnknownLogs++ < 10)
                    Logging.Log("[botw-coop] harnas van de partner : stuk %d onbekend (%08x), niet getoond", s, want);
            }

            switch (p.m_State) {
                case PieceState::None:
                case PieceState::GaveUp:
                    break;

                case PieceState::Idle:
                    /* Une creation par image au plus. */
                    if (requestedThisFrame)
                        break;
                    if (coop::game::RequestCreateActorAwake(p.m_Name, pos)) {
                        requestedThisFrame = true;
                        p.m_State = PieceState::Requested;
                        p.m_Since = s_Frames;
                        std::memcpy(p.m_RequestPos, pos, sizeof(pos));
                        Logging.Log("[botw-coop] harnas van de partner : aanmaken van \"%s\" gevraagd (stuk %d)", p.m_Name, s);
                    } else {
                        p.m_State = PieceState::GaveUp;
                        Logging.Log("[botw-coop] harnas van de partner : het spel weigert \"%s\" aan te maken", p.m_Name);
                    }
                    break;

                case PieceState::Requested: {
                    if ((s_Frames - p.m_Since) % 5 != 0)
                        break;
                    std::uintptr_t actor = coop::game::FindActor(p.m_Name, p.m_RequestPos, 8.0f);
                    for (int o = 0; o < Slots; o++)
                        if (o != s && actor != 0 && s_Pieces[o].m_Actor == actor)
                            actor = 0;
                    if (actor != 0) {
                        p.m_Actor = actor;
                        p.m_State = PieceState::Alive;
                        appeared = true;
                        Logging.Log("[botw-coop] harnas van de partner : \"%s\" GEMAAKT na %lu frames (stuk %d)",
                            p.m_Name, s_Frames - p.m_Since, s);
                    } else if (s_Frames - p.m_Since > FindTimeout) {
                        p.m_Failures++;
                        p.m_State = p.m_Failures >= MaxFailures ? PieceState::GaveUp : PieceState::Failed;
                        p.m_Since = s_Frames;
                        Logging.Log("[botw-coop] harnas van de partner : \"%s\" niet gevonden na %lu frames (mislukking %d/%d)",
                            p.m_Name, FindTimeout, p.m_Failures, MaxFailures);
                    }
                    break;
                }

                case PieceState::Failed:
                    if (s_Frames - p.m_Since > RetryAfter)
                        p.m_State = PieceState::Idle;
                    break;

                case PieceState::Alive:
                    coop::game::SetActorMtx(p.m_Actor, mtx);
                    break;
            }
        }

        /* Corps et pieces repartent ensemble : meme sequence lancee a la meme image. */
        if ((restart || appeared) && sequence != nullptr)
            for (int s = 0; s < Slots; s++)
                if (s_Pieces[s].m_State == PieceState::Alive)
                    coop::game::PlayActorSequence(s_Pieces[s].m_Actor, sequence);
        return appeared;
    }

    bool Dressed() {
        static constexpr std::uint32_t DefaultHead = Crc32("Armor_Default_Head");
        for (int s = 0; s < Slots; s++) {
            std::uint32_t want = g_Remote[s].load();
            if (s == 0 && want == 0)
                want = DefaultHead;
            const Piece& p = s_Pieces[s];
            if (want != p.m_Crc)
                return false;
            if (p.m_State != PieceState::None && p.m_State != PieceState::Alive && p.m_State != PieceState::GaveUp)
                return false;
        }
        return true;
    }

    void RemoveAll(bool deleteActors) {
        bool listed[Slots] = {};
        if (deleteActors)
            RefreshListed(listed);
        for (int s = 0; s < Slots; s++) {
            Piece& p = s_Pieces[s];
            if (p.m_Actor != 0 && deleteActors && listed[s])
                coop::game::DeleteActor(p.m_Actor);
            if (p.m_Actor != 0)
                Logging.Log("[botw-coop] harnas van de partner : stuk %d (%s) %s", s, p.m_Name,
                    deleteActors && listed[s] ? "weggehaald" : "vergeten");
            p = Piece {};
        }
    }

}
