#include "game.hpp"
#include "actor_table.hpp"
#include "arrow_rules.hpp"
#include "clock.hpp"
#include "interp.hpp"
#include "minigame_guard.hpp"
#include "dynsym.hpp"
#include "seqvalue.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

namespace coop::game {

    namespace {

        void InstallMapTileRefresh();
        void InstallBombHit();

        /* En-tete d'une note ELF (format standard, cf. elf(5) : Elf64_Nhdr). */
        struct ElfNoteHeader {
            std::uint32_t m_NameSize;
            std::uint32_t m_DescSize;
            std::uint32_t m_Type;
        };

        constexpr std::uint32_t NoteTypeGnuBuildId = 3; /* NT_GNU_BUILD_ID */

        /*
         * Adresses par version, relatives au debut du module main.
         * Chaque valeur doit avoir une source ou un test consigne dans NOTES.md.
         */
        struct Offsets {
            const char*    m_Name;
            std::uint8_t   m_BuildId[16];
            /* Variable globale : pointeur vers l'instance de uking::act::PlayerInfo.
               1.9.0 : site "player_info" de SavageWindRecomp (tools/game_sites.py),
               retrouve par motif sur notre propre dump (tools/analysis/sites.py). */
            std::uintptr_t m_PlayerInfoInstancePtr;
            /*
             * Creation d'acteur. 1.9.0 : adresses lues dans le code qui cree
             * "FldObj_ShootingStar" (ksys::world::ShootingStarMgr, decomp
             * worldShootingStarMgr.cpp), retrouve dans notre dump par la reference a
             * cette chaine (tools/analysis/xref.py, main+0x141bef0). Voir NOTES.md.
             */
            std::uintptr_t m_ActorCreatorInstancePtr;   /* ksys::act::ActorCreator::sInstance */
            std::uintptr_t m_BaseProcHeapMgrInstancePtr; /* ksys::act::BaseProcHeapMgr::sInstance */
            std::uintptr_t m_BaseProcHeapMgr_GetHeap;    /* sead::Heap* getHeap() */
            std::uintptr_t m_ActorCreator_RequestCreateActor;
            /* ksys::world::Manager::sInstance. 1.9.0 : site "world_mgr" de SavageWindRecomp,
               retrouve par motif sur notre dump (tools/analysis/sites.py). */
            std::uintptr_t m_WorldMgrInstancePtr;
            /*
             * ksys::act::BaseProc::deleteLater(DeleteReason). 1.9.0 : trouve par signature
             * (tools/analysis/find_baseproc.py : test de mState a +0x64, appel virtuel a
             * l'indice 11 de la vtable), candidat unique avec 127 appelants ; le debut de
             * la fonction concorde avec la decompilation (etat, drapeau RequestDelete a
             * +0x78, deux appels a mName.cstr(), puis BaseProcMgr).
             */
            std::uintptr_t m_BaseProc_DeleteLater;
            /*
             * ksys::act::BaseProcHandle::releaseAndWakeProc(). 1.9.0 (NOTES 5.55) : les chaines de
             * debogage de BaseProcUnit::setProc / cleanUp / reset (actBaseProcHandle.cpp) sont
             * referencees vers main+0x1516cf8..0x1516f7c ; juste avant, deux fonctions identiques
             * testent mUnit->mStatus == 2 (isProcReady) puis appellent une routine commune avec
             * 0 ou 1 ; celle-ci echange la poignee contre gDummyProcHandle, prend le BaseProc
             * (+0x10) puis, avec 1, appelle une fonction (proc, 0) = wakeUp(SleepWakeReason::_0),
             * et met mUnit a 0 au retour. Avec 1 : main+0x1516b74. L'unite y appelle aussi
             * deleteLater (main+0x1514bac) depuis BaseProcUnit::deleteProc, comme la decomp.
             */
            std::uintptr_t m_BaseProcHandle_ReleaseAndWakeProc;
        };

        constexpr Offsets s_Known[] = {
            {
                "1.9.0",
                { 0xcd, 0x57, 0xb2, 0x3f, 0xa4, 0xbb, 0xad, 0x65, 0x80, 0x3d, 0x97, 0x88, 0xc0, 0x18, 0x21, 0xee },
                0x1e13ed0,
                0x1e95430,
                0x1e93868,
                0x151cf94,
                0x1535b10,
                0x1e57580,
                0x1514bac,
                0x1516b74,
            },
        };

        /*
         * Dispositions tirees de la decompilation 1.5.0 ; a verifier sur la version
         * courante avec LogPlayerActorLayout().
         */
        constexpr std::size_t Actor_Mtx          = 0x398; /* sead::Matrix34f mMtx (actActor.h) */
        constexpr std::size_t Unit_Status        = 0x0;   /* BaseProcUnit::mStatus */
        constexpr std::size_t Unit_Proc          = 0x10;  /* BaseProcUnit::mProc */
        constexpr int         UnitStatus_Ready   = 2;

        /* Decalage du tampon de BaseProc::mName, mesure a l'execution (0 = inconnu). */
        std::size_t s_ActorNameOffset = 0;

        /* ksys::act::InstParamPack (actInstParamPack.h) : vtable, mProc, puis Buffer. */
        struct InstParamPack {
            std::uintptr_t m_Vtable   = 0;
            std::uintptr_t m_Proc     = 0;
            std::uint16_t  m_NumItems = 0;
            std::int16_t   m_Position = 0;
            std::uint8_t   m_Data[0xc0] = {};
        };
        static_assert(sizeof(InstParamPack) == 0xd8);

        constexpr std::uint8_t ParamType_Vec3 = 4; /* InstParamPack::EntryType::Vec3 */
        constexpr std::uint8_t ParamType_String = 5; /* tekst met de afsluitende 0 erbij */

        /* De sleutel gaat als adres in de InstParamPack : moet blijven bestaan. */
        constexpr const char* GearKeys[EnemyGear::Items] = { "EquipItem1", "EquipItem2", "EquipItem3", "EquipItem4", "ArrowName" };

        /* Ajoute une entree (cle, type, donnees) au format de InstParamPack::Buffer::add. */
        bool PackAdd(InstParamPack& pack, const char* key, std::uint8_t type, const void* data, std::size_t size) {
            if (pack.m_Position + sizeof(key) + 1 + size > sizeof(pack.m_Data))
                return false;
            std::memcpy(pack.m_Data + pack.m_Position, &key, sizeof(key));
            pack.m_Position += sizeof(key);
            pack.m_Data[pack.m_Position++] = type;
            std::memcpy(pack.m_Data + pack.m_Position, data, size);
            pack.m_Position += static_cast<std::int16_t>(size);
            pack.m_NumItems++;
            return true;
        }

        std::uintptr_t MainBase() {
            return exl::util::GetMainModuleInfo().m_Total.m_Start;
        }

        /*
         * Disposition de uking::act::PlayerInfo, d'apres la decompilation 1.5.0
         * (src/Game/Actor/Player/actPlayerInfo.h) : vtable, disposer (0x20), sept
         * objets Info (8 octets chacun), puis mPlayerActor, deux BaseProcLink (0x10),
         * mPlayerPos. Recoupement 1.9.0 : SavageWindRecomp ecrit l'endurance a +0xa4,
         * ce qui correspond a mStaminaCurrentMax dans cette meme disposition.
         */
        constexpr std::size_t PlayerInfo_PlayerActor = 0x60;
        constexpr std::size_t PlayerInfo_PlayerPos   = 0x88;

        const Offsets* s_Offsets = nullptr;

        /*
         * Lit la note GNU build-id de main. `skip` : nombre de notes a passer (Eden : la premiere note
         * trouvee n'est pas celle de main 1.9.0, essai e2 du 2026-11-16 ; on essaie donc les suivantes).
         * `atOff` recoit la position de la note dans la zone lue.
         */
        bool ReadMainBuildId(std::uint8_t out[16], std::uint32_t& outSize, int skip = 0, std::size_t* atOff = nullptr) {
            const auto& info = exl::util::GetMainModuleInfo();
            const auto start = info.m_Rodata.m_Start;
            const auto size = info.m_Rodata.m_Size;
            if (size < sizeof(ElfNoteHeader) + 4)
                return false;

            const auto* base = reinterpret_cast<const std::uint8_t*>(start);
            const std::size_t last = size - (sizeof(ElfNoteHeader) + 4);

            for (std::size_t off = 0; off <= last; off += 4) {
                ElfNoteHeader hdr;
                std::memcpy(&hdr, base + off, sizeof(hdr));

                if (hdr.m_Type != NoteTypeGnuBuildId || hdr.m_NameSize != 4)
                    continue;
                if (hdr.m_DescSize == 0 || hdr.m_DescSize > 0x40)
                    continue;
                if (std::memcmp(base + off + sizeof(hdr), "GNU\0", 4) != 0)
                    continue;

                const std::size_t descOff = off + sizeof(hdr) + 4;
                if (descOff + hdr.m_DescSize > size)
                    continue;
                if (skip-- > 0)
                    continue;

                if (atOff != nullptr)
                    *atOff = off;
                std::memset(out, 0, 16);
                std::memcpy(out, base + descOff, hdr.m_DescSize < 16 ? hdr.m_DescSize : 16);
                outSize = hdr.m_DescSize;
                return true;
            }
            return false;
        }

    }

    void Init() {
        std::uint8_t id[16] = {};
        std::uint32_t idSize = 0;
        if (!ReadMainBuildId(id, idSize)) {
            Logging.Log("[botw-coop] build id van main niet gevonden : spelfuncties uitgeschakeld");
            return;
        }

        char hex[33];
        for (int i = 0; i < 16; i++)
            std::snprintf(hex + i * 2, 3, "%02x", id[i]);

        /* Notes suivantes essayees si la premiere n'est pas connue (Eden, voir ReadMainBuildId). */
        for (int note = 0; note < 16 && s_Offsets == nullptr; note++) {
            std::uint8_t other[16] = {};
            std::uint32_t otherSize = 0;
            std::size_t at = 0;
            if (note > 0 && !ReadMainBuildId(other, otherSize, note, &at))
                break;
            const std::uint8_t* cand = note == 0 ? id : other;
            for (const auto& known : s_Known) {
                if (std::memcmp(known.m_BuildId, cand, 16) == 0) {
                    s_Offsets = &known;
                    if (note > 0) {
                        std::memcpy(id, cand, 16);
                        idSize = otherSize;
                        for (int i = 0; i < 16; i++)
                            std::snprintf(hex + i * 2, 3, "%02x", id[i]);
                        Logging.Log("[botw-coop] build id : note %d van main (op +0x%lx van zijn alleen-lezen zone)", note, at);
                    }
                    break;
                }
            }
        }
        if (s_Offsets == nullptr) {
            const auto& m = exl::util::GetMainModuleInfo();
            Logging.Log("[botw-coop] main : tekst %016lx +0x%lx, alleen-lezen %016lx +0x%lx, data %016lx +0x%lx",
                m.m_Text.m_Start, m.m_Text.m_Size, m.m_Rodata.m_Start, m.m_Rodata.m_Size, m.m_Data.m_Start, m.m_Data.m_Size);
        }

        Logging.Log("[botw-coop] build id main : %s (%u bytes) -> %s",
            hex, idSize, s_Offsets ? s_Offsets->m_Name : "VERSION INCONNUE, fonctions de jeu desactivees");
        if (s_Offsets != nullptr) {
            InstallMapTileRefresh();
            InstallBombHit();
        }
    }

    bool IsSupported() {
        return s_Offsets != nullptr;
    }

    namespace {
        /*
         * Lectures protegees. Les pointeurs lus dans la memoire du jeu peuvent etre
         * perimes (acteur detruit, changement de zone). Avant de dereferencer, on
         * verifie que la plage est mappee en lecture (svcQueryMemory), avec un petit
         * cache des plages deja validees, vide toutes les 600 images.
         */
        /* Ook de netwerkdraad en haken in het spel lezen hierdoor. m_Check sluit een half geschreven bereik uit : dat zou
           een adres dat niet bestaat goedkeuren. */
        struct Range {
            static constexpr std::uintptr_t Mark = 0x5a17c3e9b4d2f681;
            std::atomic<std::uintptr_t> m_Start { 0 }, m_End { 0 }, m_Check { 0 };
            void Set(std::uintptr_t start, std::uintptr_t end) {
                m_Start.store(start, std::memory_order_relaxed);
                m_End.store(end, std::memory_order_relaxed);
                m_Check.store(start ^ (end << 1) ^ Mark, std::memory_order_relaxed);
            }
            bool Holds(std::uintptr_t addr, std::uintptr_t stop) const {
                const auto start = m_Start.load(std::memory_order_relaxed), end = m_End.load(std::memory_order_relaxed);
                return addr >= start && stop <= end && m_Check.load(std::memory_order_relaxed) == (start ^ (end << 1) ^ Mark);
            }
            bool Get(std::uintptr_t& start, std::uintptr_t& end) const {
                start = m_Start.load(std::memory_order_relaxed), end = m_End.load(std::memory_order_relaxed);
                return m_Check.load(std::memory_order_relaxed) == (start ^ (end << 1) ^ Mark);
            }
        };
        /* La derniere plage trouvee est essayee en premier. 64 plages n'evitaient pas les ~250
           appels systeme par image du releve des acteurs (mesure du 2026-11-14, regle autrement :
           WasListed) et ralentissaient la relecture des drapeaux : on gardait 8.
           Sinds 28-12-2026 : 24. Met 8 verdrongen de onderdelen elkaars bereik, dus elk beeld toch een vraag aan het systeem, en
           als alle kernen bezet zijn duurt die af en toe 70 tot 150 ms : een zichtbare hapering (ongeveer twee per minuut). */
        constexpr int RangeCount = 24;
        Range s_Ranges[RangeCount] = {};
        std::atomic<int> s_NextRange { 0 };
        std::atomic<int> s_LastHit { 0 };
        std::uint64_t s_Refused = 0;
        std::uint64_t s_Queries = 0; /* appels a svcQueryMemory (mesure) */
        std::uint32_t s_FramesSinceFlush = 0;

        bool CanRead(std::uintptr_t addr, std::size_t size) {
            if (addr < 0x10000 || addr + size < addr)
                return false;
            if (s_Ranges[s_LastHit.load(std::memory_order_relaxed)].Holds(addr, addr + size))
                return true;
            for (int i = 0; i < RangeCount; i++)
                if (s_Ranges[i].Holds(addr, addr + size)) {
                    s_LastHit.store(i, std::memory_order_relaxed);
                    return true;
                }
            /* Une plage peut chevaucher deux regions lisibles voisines (tas decoupe en blocs sous
               Eden) : on suit les regions tant qu'elles se touchent et restent lisibles. Avant le
               2026-12-19, un acteur a cheval sur deux regions etait refuse et TakeSnapshot arretait
               son releve sur lui : les acteurs suivants manquaient (reacteurs-torches et coque de
               Rudania absents de `actors`). */
            const std::uintptr_t end = addr + size;
            std::uintptr_t cur = addr;
            for (int step = 0; step < 8; step++) {
                MemoryInfo mi;
                u32 pageInfo;
                s_Queries++;
                if (R_FAILED(svcQueryMemory(&mi, &pageInfo, cur)) || (mi.perm & Perm_R) == 0) {
                    s_Refused++;
                    return false;
                }
                const std::uintptr_t regionEnd = mi.addr + mi.size;
                const int next = s_NextRange.load(std::memory_order_relaxed);
                s_Ranges[next].Set(mi.addr, regionEnd);
                s_LastHit.store(next, std::memory_order_relaxed);
                s_NextRange.store((next + 1) % RangeCount, std::memory_order_relaxed);
                if (end <= regionEnd)
                    return true;
                if (regionEnd <= cur)
                    break;
                cur = regionEnd;
            }
            s_Refused++;
            return false;
        }
    }

    namespace {
        std::atomic<bool> s_WorldReady { false };
        std::atomic<bool> s_HasPlayer { false };
        std::uint32_t s_ReadyFrames = 0;
        std::uint64_t s_Frame = 0; /* images vues par OnFrameStart (releve des acteurs, plus bas) */
        FrameStartCost s_StartCost; /* meting van het laatste beeld ; alleen de speldraad */
        bool ComputeWorldReadyNow(PlayerState& player);
        void WatchLoading(bool ready, const PlayerState& player);

        struct StageKey {
            char m_Value[64] = {};
        };

        struct StagePose {
            StageKey m_Stage;
            float m_Mtx[12] = {};
            std::uint64_t m_Revision = 0;
            std::uint32_t m_AtMs = 0;
        };

        SeqValue<StagePose> s_StagePose;
        StageKey s_PreviousStageCandidate;
        bool s_StageWasKnown = false;
        std::uint64_t s_StageRevision = 0;

        bool ReadStagePart(std::uintptr_t offset, char (&out)[32]) {
            /* ksys::StageInfo : FixedSafeString<32>, pointeur texte a +8 vers le
               tampon interne a +0x14. Disposition confirmee dans le dump 1.9.0. */
            constexpr std::size_t TextPointer = 0x08;
            constexpr std::size_t TextBuffer = 0x14;
            const auto part = MainBase() + offset;
            if (!CanRead(part, TextBuffer + sizeof(out)))
                return false;

            std::uintptr_t text = 0;
            std::memcpy(&text, reinterpret_cast<const void*>(part + TextPointer), sizeof(text));
            if (text != part + TextBuffer)
                return false;

            std::memcpy(out, reinterpret_cast<const void*>(text), sizeof(out));
            for (const char c : out) {
                if (c == '\0')
                    return out[0] != '\0';
                if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
                        || (c >= '0' && c <= '9') || c == '_' || c == '-'))
                    return false;
            }
            return false;
        }

        StageKey CurrentStageKey() {
            if (s_Offsets == nullptr)
                return {};
            /* Getters de StageInfo dans main 1.9.0 : type 0x1208304, nom 0x12082f8. */
            constexpr std::uintptr_t MapType = 0x1dae3a0;
            constexpr std::uintptr_t MapName = 0x1dae3d8;
            char type[32], name[32];
            if (!ReadStagePart(MapType, type) || !ReadStagePart(MapName, name))
                return {};

            StageKey stage;
            if (std::strcmp(type, "MainField") == 0)
                std::memcpy(stage.m_Value, type, sizeof("MainField"));
            else
                std::snprintf(stage.m_Value, sizeof(stage.m_Value), "%s/%s", type, name);
            return stage;
        }

        void UpdateStagePose(bool ready, const PlayerState& player) {
            /* Le jeu ecrit le nom puis le type. Attendre deux images identiques
               avant de publier une nouvelle scene, et retirer l'ancienne tout de suite. */
            const StageKey candidate = ready ? CurrentStageKey() : StageKey {};
            const StageKey stage = std::strcmp(candidate.m_Value, s_PreviousStageCandidate.m_Value) == 0
                ? candidate : StageKey {};
            s_PreviousStageCandidate = candidate;
            static coop::interp::SteadyClock s_Steady; /* elk beeld een stap, anders is de beeldtijd niet te schatten */
            const double at = s_Steady.Step(static_cast<double>(coop::clock::NowUs()) / 1000.0);
            const bool known = stage.m_Value[0] != '\0';
            if (!known && !s_StageWasKnown)
                return;
            StagePose pose { stage };
            if (known) {
                if (!s_StageWasKnown)
                    ++s_StageRevision;
                pose.m_Revision = s_StageRevision;
                pose.m_AtMs = static_cast<std::uint32_t>(static_cast<std::uint64_t>(at));
                GetActorMtx(player.m_PlayerActor, pose.m_Mtx);
            }
            s_StagePose.Store(pose);
            s_StageWasKnown = known;
        }
    }

    void OnFrameStart() {
        s_Frame++; /* nouveau releve de la liste des acteurs a la premiere demande */
        s_StartCost = {};
        const std::uint64_t queriesBefore = s_Queries;
        /* Elk bereik wordt na 600 beelden opnieuw gevraagd, een voor een : niet allemaal in hetzelfde beeld. */
        if (++s_FramesSinceFlush >= 600 / RangeCount) {
            static int s_Oldest = 0;
            s_FramesSinceFlush = 0;
            s_StartCost.m_Flushed = true;
            s_Ranges[s_Oldest].Set(0, 0);
            s_Oldest = (s_Oldest + 1) % RangeCount;
        }
        /* Pret apres 30 images consecutives (~1 s) ; plus pret des la premiere image contraire. */
        PlayerState player;
        s_ReadyFrames = ComputeWorldReadyNow(player) ? s_ReadyFrames + 1 : 0;
        s_StartCost.m_Queries = static_cast<std::uint32_t>(s_Queries - queriesBefore);
        const bool ready = s_ReadyFrames >= 30;
        s_HasPlayer.store(player.m_PlayerActor != 0, std::memory_order_relaxed);
        UpdateStagePose(ready, player);
        WatchLoading(ready, player);
        if (ready != s_WorldReady.load(std::memory_order_relaxed)) {
            s_WorldReady.store(ready, std::memory_order_release);
            Logging.Log("[botw-coop] wereld : %s", ready ? "klaar (speleractor actief)" : "niet meer klaar (laden of titelscherm)");
        }
    }

    const FrameStartCost& LastFrameStartCost() { return s_StartCost; }

    bool HasPlayer() { return s_HasPlayer.load(std::memory_order_relaxed); }

    bool IsWorldReady() {
        return s_WorldReady.load(std::memory_order_acquire);
    }

    bool ReadStageKey(char (&out)[64]) {
        StagePose pose;
        const bool known = s_StagePose.TryLoad(pose) && pose.m_Stage.m_Value[0] != '\0';
        std::memcpy(out, pose.m_Stage.m_Value, sizeof(out));
        return known;
    }

    LoadedStage ReadLoadedStage() {
        LoadedStage stage;
        StagePose pose;
        if (s_StagePose.TryLoad(pose) && pose.m_Revision != 0) {
            std::memcpy(stage.m_Key, pose.m_Stage.m_Value, sizeof(stage.m_Key));
            stage.m_Revision = pose.m_Revision;
        }
        return stage;
    }

    bool ReadStagePose(float (&mtx)[12], LoadedStage& stage, std::uint32_t* atMs) {
        stage = {};
        StagePose pose;
        if (!s_StagePose.TryLoad(pose) || pose.m_Revision == 0)
            return false;
        std::memcpy(mtx, pose.m_Mtx, sizeof(mtx));
        if (atMs != nullptr)
            *atMs = pose.m_AtMs;
        std::memcpy(stage.m_Key, pose.m_Stage.m_Value, sizeof(stage.m_Key));
        stage.m_Revision = pose.m_Revision;
        return true;
    }

    bool CanReadMemory(std::uintptr_t addr, std::size_t size) {
        return CanRead(addr, size);
    }

    bool ReadableRange(std::uintptr_t addr, std::size_t size, std::uintptr_t& start, std::uintptr_t& end) {
        if (!CanRead(addr, size))
            return false;
        if (!s_Ranges[s_LastHit.load(std::memory_order_relaxed)].Get(start, end) || addr < start || addr + size > end) {
            start = addr;
            end = addr + size;
        }
        return true;
    }

    std::uint64_t RefusedReads() {
        return s_Refused;
    }

    std::uint64_t MemoryQueries() {
        return s_Queries;
    }

    bool ReadPlayer(PlayerState& out) {
        out = {};
        if (s_Offsets == nullptr)
            return false;

        const auto mainBase = exl::util::GetMainModuleInfo().m_Total.m_Start;
        const auto info = *reinterpret_cast<const std::uintptr_t*>(mainBase + s_Offsets->m_PlayerInfoInstancePtr);
        if (info == 0 || !CanRead(info, PlayerInfo_PlayerPos + 12))
            return false;

        out.m_PlayerInfo = info;
        out.m_PlayerActor = *reinterpret_cast<const std::uintptr_t*>(info + PlayerInfo_PlayerActor);
        std::memcpy(out.m_Pos, reinterpret_cast<const void*>(info + PlayerInfo_PlayerPos), sizeof(out.m_Pos));
        return true;
    }

    namespace {
        /*
         * Dispositions tirees de la decompilation 1.5.0 (worldManager.h, worldTimeMgr.h,
         * worldWeatherMgr.h) ; a confirmer sur la version courante par les valeurs lues
         * (nombre de gestionnaires plausible, heure entre 0 et 360 qui avance).
         */
        constexpr std::size_t World_MgrsCount   = 0x5c0; /* sead::PtrArray<Job> mMgrs : nombre */
        constexpr std::size_t World_MgrsBuffer  = 0x5c8; /* ... et tableau de pointeurs */
        constexpr int         World_MgrIdxTime    = 0;   /* Manager::getTimeMgr() */
        constexpr int         World_MgrIdxWeather = 3;   /* Manager::getWeatherMgr() */
        constexpr std::size_t Time_Time           = 0xb8;
        constexpr std::size_t Time_NewTime        = 0xc0;
        constexpr std::size_t Time_TimeStep       = 0xc4;
        constexpr std::size_t Time_BloodMoonTimer = 0xc8;
        constexpr std::size_t Time_NumberOfDays   = 0x13c;
        constexpr std::size_t Weather_Weather     = 0x28;

        template<typename T>
        T Peek(std::uintptr_t addr) {
            T value;
            std::memcpy(&value, reinterpret_cast<const void*>(addr), sizeof(T));
            return value;
        }

        /* Pointeur plausible vers le tas du jeu (evite de dereferencer n'importe quoi). */
        bool LooksLikeHeapPtr(std::uintptr_t p) {
            return p > 0x10000000ull && p < 0x8000000000ull && (p & 7) == 0;
        }
    }

    bool ReadCameraHeading(float& x, float& z) {
        /* 1.9.0 : zelfde weg als ruta_telemetry.cpp (0x10ed800, 0xeb2a34). De eerste rij van de kijkmatrix is « rechts » :
           die blijft vlak, ook als de camera recht omhoog of omlaag kijkt. */
        const auto manager = CanRead(MainBase() + 0x1e39d10, 8) ? Peek<std::uintptr_t>(MainBase() + 0x1e39d10) : 0;
        if (!LooksLikeHeapPtr(manager) || !CanRead(manager + 0x38, 0xe0) || Peek<std::uintptr_t>(manager + 0x38) != MainBase() + 0x1d05380)
            return false;
        const auto index = Peek<std::uint32_t>(manager + 0x104);
        const auto view = index < 2 ? Peek<std::uintptr_t>(manager + 0x108 + index * 8) : 0;
        if (!LooksLikeHeapPtr(view) || !CanRead(view + 8, 12))
            return false;
        const float rx = Peek<float>(view + 8), rz = Peek<float>(view + 16);
        const float length = std::sqrt(rx * rx + rz * rz);
        if (!(length > 0.5f && length < 1.1f))
            return false;
        x = rz / length;
        z = -rx / length;
        return true;
    }

    bool ReadWorld(WorldState& out) {
        out = {};
        if (s_Offsets == nullptr || s_Offsets->m_WorldMgrInstancePtr == 0)
            return false;

        const auto mgr = Peek<std::uintptr_t>(MainBase() + s_Offsets->m_WorldMgrInstancePtr);
        if (!LooksLikeHeapPtr(mgr) || !CanRead(mgr, World_MgrsBuffer + 8))
            return false;
        out.m_WorldMgr = mgr;

        out.m_NumMgrs = Peek<std::int32_t>(mgr + World_MgrsCount);
        const auto buffer = Peek<std::uintptr_t>(mgr + World_MgrsBuffer);
        if (out.m_NumMgrs <= World_MgrIdxWeather || out.m_NumMgrs > 32 || !LooksLikeHeapPtr(buffer)
            || !CanRead(buffer, sizeof(std::uintptr_t) * (World_MgrIdxWeather + 1)))
            return false;

        const auto timeMgr = Peek<std::uintptr_t>(buffer + sizeof(std::uintptr_t) * World_MgrIdxTime);
        const auto weatherMgr = Peek<std::uintptr_t>(buffer + sizeof(std::uintptr_t) * World_MgrIdxWeather);
        if (!LooksLikeHeapPtr(timeMgr) || !CanRead(timeMgr, 0x150))
            return false;

        out.m_TimeMgr = timeMgr;
        out.m_Time = Peek<float>(timeMgr + Time_Time);
        out.m_TimeStep = Peek<float>(timeMgr + Time_TimeStep);
        out.m_BloodMoonTimer = Peek<float>(timeMgr + Time_BloodMoonTimer);
        out.m_NumberOfDays = Peek<std::int32_t>(timeMgr + Time_NumberOfDays);
        if (LooksLikeHeapPtr(weatherMgr) && CanRead(weatherMgr, Weather_Weather + 1))
            out.m_Weather = Peek<std::uint8_t>(weatherMgr + Weather_Weather);
        /* Huidig klimaat : Manager+0x780. Daaruit haalt het spel het weer (main+0x1431c3c) ; bij een wissel schrijft het het
           oude naar +0x784 en het nieuwe naar +0x780 (main+0x14360e4). Tot 24-12-2026 lazen wij +0x784, dus het vorige :
           meting cl3 (NOTES 5.45) zag na een reis alleen dat veld veranderen. */
        constexpr std::size_t World_Climate = 0x780;
        if (CanRead(mgr, World_Climate + 4)) {
            const int climate = Peek<std::int32_t>(mgr + World_Climate);
            out.m_Climate = climate >= 0 && climate < 64 ? climate : -1;
        }
        return true;
    }

    bool RequestWorldTime(float time) {
        WorldState st;
        if (!ReadWorld(st))
            return false;
        if (!(time >= 0.0f && time < 360.0f))
            return false;
        std::memcpy(reinterpret_cast<void*>(st.m_TimeMgr + Time_NewTime), &time, sizeof(time));
        return true;
    }

    bool SetBloodMoonTimerField(float value) {
        WorldState st;
        if (!ReadWorld(st) || !(value >= 0.0f && value < 100000.0f))
            return false;
        std::memcpy(reinterpret_cast<void*>(st.m_TimeMgr + Time_BloodMoonTimer), &value, sizeof(value));
        return true;
    }

    namespace {
        /* decomp 1.5.0 (worldTimeMgr.h), in 1.9.0 nagekeken : +0x144 wordt in calc_ afgeteld en zet bij 0 WM_BloodyDay uit ;
           +0x151 leest en wist alleen main+0xc40718 (GameScene, wereld ontladen), dat dan main+0xd4ec20 roept. */
        constexpr std::size_t Time_BloodyEndReserve = 0x144;
        constexpr std::size_t Time_ResetOnUnload    = 0x151;
        /* gdt::Manager : +0xc18 bit 3 = bezig met terugzetten, +0xc1c bit 1 = de vlaggen van de bloedmaan (main+0x112c420). */
        constexpr std::uintptr_t GdtManagerPtr    = 0x1e3b188;
        constexpr std::uintptr_t RequestMoonReset = 0xd4ec20;
        constexpr std::size_t    Gdt_BitFlags = 0xc18, Gdt_ResetFlags = 0xc1c;

        std::uintptr_t GdtManager() {
            if (s_Offsets == nullptr)
                return 0;
            const auto mgr = Peek<std::uintptr_t>(MainBase() + GdtManagerPtr);
            return LooksLikeHeapPtr(mgr) && CanRead(mgr + Gdt_BitFlags, 8) ? mgr : 0;
        }
    }

    bool ReadMoonState(const WorldState& world, MoonState& out) {
        if (world.m_TimeMgr == 0 || !CanRead(world.m_TimeMgr, Time_ResetOnUnload + 1))
            return false;
        out.m_RedEnd = Peek<std::int32_t>(world.m_TimeMgr + Time_BloodyEndReserve);
        out.m_ResetOnUnload = Peek<std::uint8_t>(world.m_TimeMgr + Time_ResetOnUnload) != 0;
        return true;
    }

    bool SetMoonResetOnUnload(bool on) {
        WorldState st;
        MoonState moon;
        if (!ReadWorld(st) || !ReadMoonState(st, moon) || Peek<std::uint8_t>(st.m_TimeMgr + Time_ResetOnUnload) > 1)
            return false;
        *reinterpret_cast<std::uint8_t*>(st.m_TimeMgr + Time_ResetOnUnload) = on ? 1 : 0;
        return true;
    }

    bool IsMoonWiping() {
        const auto mgr = GdtManager();
        return mgr != 0 && (Peek<std::uint32_t>(mgr + Gdt_BitFlags) & 8) != 0 && (Peek<std::uint32_t>(mgr + Gdt_ResetFlags) & 2) != 0;
    }

    bool RequestMoonWipe() {
        /* Niet samen met een andere wisbeurt (nieuwe dag, dieren) : zijn teller zou halverwege staan. */
        const auto mgr = GdtManager();
        if (mgr == 0 || (Peek<std::uint32_t>(mgr + Gdt_BitFlags) & 8) != 0)
            return false;
        reinterpret_cast<void (*)()>(MainBase() + RequestMoonReset)();
        return true;
    }

    /*
     * Demande de meteo. Source : decomp 1.5.0, worldManager.h / .cpp. Les noms des champs
     * voisins (_79c, _7b8, _7d5) donnent les decalages : mWeatherTypeTimer (int) +0x794,
     * mWeatherType (octet) +0x7d1, _7d5, mWeatherSetForDemo +0x7d6. setWeatherType() ecrit
     * mWeatherType et remet mWeatherTypeTimer a 4 : la demande doit donc etre renouvelee.
     * A confirmer en 1.9.0 par les valeurs lues (essai kt).
     */
    constexpr std::size_t World_WeatherTypeTimer = 0x794;
    constexpr std::size_t World_WeatherType      = 0x7d1;
    constexpr std::size_t World_WeatherForDemo   = 0x7d6;

    bool ReadWeatherRequest(int& type, int& timer, int& forDemo) {
        WorldState st;
        if (!ReadWorld(st) || !CanRead(st.m_WorldMgr, 0x7e0))
            return false;
        type = Peek<std::uint8_t>(st.m_WorldMgr + World_WeatherType);
        timer = Peek<std::int32_t>(st.m_WorldMgr + World_WeatherTypeTimer);
        forDemo = Peek<std::uint8_t>(st.m_WorldMgr + World_WeatherForDemo);
        return true;
    }

    bool RequestWeather(int type) {
        int cur = 0, timer = 0, forDemo = 0;
        if (type < 0 || type > 8 || !ReadWeatherRequest(cur, timer, forDemo))
            return false;
        /* Garde-fous : rien pendant une cinematique qui regle la meteo, et rien si le
           minuteur n'a pas une valeur plausible (decalage faux sur cette version). */
        if (forDemo != 0 || timer < 0 || timer > 4)
            return false;
        WorldState st;
        ReadWorld(st);
        *reinterpret_cast<std::uint8_t*>(st.m_WorldMgr + World_WeatherType) = static_cast<std::uint8_t>(type);
        const std::int32_t four = 4;
        std::memcpy(reinterpret_cast<void*>(st.m_WorldMgr + World_WeatherTypeTimer), &four, sizeof(four));
        return true;
    }

    void DropWeatherRequest() {
        WorldState st;
        int type = 0, timer = 0, forDemo = 0;
        if (!ReadWorld(st) || !ReadWeatherRequest(type, timer, forDemo) || forDemo != 0)
            return;
        const std::int32_t none = 0;
        std::memcpy(reinterpret_cast<void*>(st.m_WorldMgr + World_WeatherTypeTimer), &none, sizeof(none));
    }

    namespace {
        /* ksys::world::WeatherMgr, 1.9.0 : tabel +0x2a (gelezen in main+0x142c72c en verder), weekdag +0x31c, regen bij
           zonneschijn +0x393. main+0x1428d80 bewaart de tabel, zoals het spel zelf doet na het opschuiven (main+0x14295c0). */
        constexpr std::size_t    Weather_Table = 0x2a, Weather_WeekDay = 0x31c, Weather_SunShower = 0x393;
        constexpr std::size_t    World_StageType = 0x6b8; /* 1 : open wereld */
        constexpr std::uintptr_t SaveClimateWeathers = 0x1428d80;

        std::uintptr_t WeatherMgr(const WorldState& world) {
            if (world.m_WorldMgr == 0)
                return 0;
            const auto mgr = Peek<std::uintptr_t>(Peek<std::uintptr_t>(world.m_WorldMgr + World_MgrsBuffer) + sizeof(std::uintptr_t) * World_MgrIdxWeather);
            return LooksLikeHeapPtr(mgr) && CanRead(mgr, 0x398) ? mgr : 0;
        }
    }

    bool ReadSky(const WorldState& world, SkyState& out) {
        const auto mgr = WeatherMgr(world);
        if (mgr == 0)
            return false;
        std::memcpy(out.m_Table.m_Types, reinterpret_cast<const void*>(mgr + Weather_Table), sizeof(out.m_Table.m_Types));
        for (const auto type : out.m_Table.m_Types)
            if (type > coop::sky_rules::LastType)
                return false;
        out.m_Table.m_Day = world.m_NumberOfDays;
        out.m_WeekDay = Peek<std::int32_t>(mgr + Weather_WeekDay);
        out.m_OpenWorld = Peek<std::int32_t>(world.m_WorldMgr + World_StageType) == 1;
        return true;
    }

    void WriteSky(const WorldState& world, const coop::sky_rules::Table& table) {
        const auto mgr = WeatherMgr(world);
        if (mgr == 0)
            return;
        std::memcpy(reinterpret_cast<void*>(mgr + Weather_Table), table.m_Types, sizeof(table.m_Types));
        reinterpret_cast<void (*)(std::uintptr_t)>(MainBase() + SaveClimateWeathers)(mgr);
    }

    float ClearHaze(const WorldState& world) {
        /* 1.9.0 : een van de beheerders in mMgrs (vtable main+0x1d50d78, gemaakt in main+0x1424980) houdt op +0x38 het vocht bij, 0 tot 100.
           In sneeuw en woestijn volgt dat de wind (main+0x1424ec0, elk beeld een klein stapje) en de omgeving maakt er mist van. Elk
           beeld op 0 : geen mist. Laten we hem los, dan loopt hij vanzelf terug naar zijn gewone waarde. */
        constexpr std::uintptr_t Vtable = 0x1d50d78;
        constexpr std::size_t Moisture = 0x38;
        const auto buffer = Peek<std::uintptr_t>(world.m_WorldMgr + World_MgrsBuffer);
        if (!LooksLikeHeapPtr(buffer) || !CanRead(buffer, sizeof(std::uintptr_t) * static_cast<std::size_t>(world.m_NumMgrs)))
            return -1.0f;
        for (int i = 0; i < world.m_NumMgrs; i++) {
            const auto mgr = Peek<std::uintptr_t>(buffer + sizeof(std::uintptr_t) * static_cast<std::size_t>(i));
            if (!LooksLikeHeapPtr(mgr) || !CanRead(mgr, Moisture + 4) || Peek<std::uintptr_t>(mgr) != MainBase() + Vtable)
                continue;
            const float was = Peek<float>(mgr + Moisture);
            if (!(was >= 0.0f && was <= 100.0f))
                return -1.0f;
            *reinterpret_cast<float*>(mgr + Moisture) = 0.0f;
            return was;
        }
        return -1.0f;
    }

    void SetSunShower(const WorldState& world, bool on) {
        if (const auto mgr = WeatherMgr(world); mgr != 0)
            *reinterpret_cast<std::uint8_t*>(mgr + Weather_SunShower) = on ? 1 : 0;
    }

    bool DebugUnfreezeTime() {
        /* worldTimeMgr.h : ... mMoonType (0x14c), mPlayedDemo103Or997 (0x14d). Le champ
           voisin "_14b" de la decomp confirme la numerotation. */
        constexpr std::size_t Time_PlayedDemo103Or997 = 0x14d;
        WorldState st;
        if (!ReadWorld(st))
            return false;
        *reinterpret_cast<std::uint8_t*>(st.m_TimeMgr + Time_PlayedDemo103Or997) = 1;
        /* mFindDungeonActivated, le champ suivant (worldTimeMgr.h) : tant qu'il est faux,
           calc_ bloque l'heure a 11 h (`if (!mFindDungeonActivated && mTime >= 11_h)`). */
        *reinterpret_cast<std::uint8_t*>(st.m_TimeMgr + Time_PlayedDemo103Or997 + 1) = 1;
        return true;
    }

    namespace {
        bool RequestCreateActorImpl(const char* name, const float pos[3], ActorHandle* handle, const EnemyGear* gear = nullptr, bool first = false);

        /*
         * Releve de ActorCreator::mActorList (voir LogNearbyActors), fait une seule fois par image.
         * Mesure du 2026-11-14 (essais vi1, vd1) : armure, armes, pantin et monde pret parcouraient
         * chacun la liste plusieurs fois par image, et le plugin montait de 0,2 a 1-3 ms par image.
         * Tous les appelants tournent dans le fil du jeu, entre deux images : la liste ne change pas
         * pendant ce temps (les creations et destructions demandees par le plugin sont differees).
         */
        constexpr int MaxSnapshot = 8192;
        std::uintptr_t s_Snapshot[MaxSnapshot];
        int s_SnapshotCount = 0;
        bool s_SnapshotComplete = false;
        std::uint64_t s_SnapshotFrame = ~0ull;

        /* Un acteur qui figurait dans le releve precedent et qui est encore chaine dans la liste
           est vivant (le jeu le retire de la liste avant de le liberer, et le releve se fait dans
           son fil, entre deux images) ; inutile de redemander si sa memoire est lisible. Mesure du
           2026-11-14 : ~250 appels a svcQueryMemory par image sans cela, cache de plages ou non.
           La table garde aussi les tests de nom deja faits (ForEachNamedActor). */
        using Actors = coop::ActorTable<2048>;
        Actors s_Actors;
        std::uint16_t s_SnapshotSlot[MaxSnapshot]; /* plek in s_Actors van elke acteur uit s_Snapshot */

        void TakeSnapshot() {
            const std::uint64_t t0 = coop::clock::NowUs();
            s_Actors.Begin();
            s_SnapshotFrame = s_Frame;
            s_SnapshotCount = 0;
            s_SnapshotComplete = false;
            if (s_Offsets == nullptr)
                return;
            const auto creator = Peek<std::uintptr_t>(MainBase() + s_Offsets->m_ActorCreatorInstancePtr);
            if (!LooksLikeHeapPtr(creator) || !CanRead(creator, 0x60))
                return;
            const auto sentinel = creator + 0x38;
            const auto count = Peek<std::int32_t>(sentinel + 0x10);
            const auto nodeOffset = Peek<std::int32_t>(sentinel + 0x14);
            if (count <= 0 || count > 20000 || nodeOffset < 0 || nodeOffset > 0x2000)
                return;
            auto node = Peek<std::uintptr_t>(sentinel + 0x8);
            for (int i = 0; i < count && s_SnapshotCount < MaxSnapshot && node != sentinel && LooksLikeHeapPtr(node); i++) {
                const auto actor = node - static_cast<std::uintptr_t>(nodeOffset);
                /* Tout l'acteur jusqu'a son noeud de liste doit etre lisible (deja verifie s'il
                   etait dans le releve precedent). */
                if (!s_Actors.WasListed(actor) && !CanRead(actor, static_cast<std::size_t>(nodeOffset) + 0x10)) {
                    static int s_TruncLogs = 0;
                    if (s_TruncLogs < 5) {
                        s_TruncLogs++;
                        Logging.Log("[botw-coop] acteurs : releve arrete a %d/%d (acteur %lx illisible)",
                            s_SnapshotCount, count, static_cast<unsigned long>(actor));
                    }
                    return;
                }
                s_SnapshotSlot[s_SnapshotCount] = s_Actors.Add(actor, GetActorId(actor),
                    s_ActorNameOffset != 0 ? reinterpret_cast<const char*>(actor + s_ActorNameOffset) : nullptr);
                s_Snapshot[s_SnapshotCount++] = actor;
                node = Peek<std::uintptr_t>(node + 0x8);
            }
            s_SnapshotComplete = s_SnapshotCount == count;
            s_StartCost.m_WalkUs = static_cast<std::uint32_t>(coop::clock::NowUs() - t0);
            s_StartCost.m_Actors = s_SnapshotCount;
        }

        /* Appelle fn(actor) pour chaque acteur du releve de l'image ; arret si fn renvoie true. */
        template<typename Fn>
        void ForEachActor(Fn fn) {
#ifdef COOP_PERF_OLDWALK
            /* Mesure de comparaison : ancien comportement, un parcours complet a chaque appel. */
            TakeSnapshot();
#else
            if (s_SnapshotFrame != s_Frame)
                TakeSnapshot();
#endif
            for (int i = 0; i < s_SnapshotCount; i++)
                if (fn(s_Snapshot[i]))
                    return;
        }

        ActorInfo InfoOf(std::uintptr_t actor) {
            ActorInfo info {};
            info.m_Actor = actor;
            info.m_HashId = Peek<std::uint32_t>(actor + 0x640);
            info.m_Name = reinterpret_cast<const char*>(actor + s_ActorNameOffset);
            GetActorPos(actor, info.m_Pos);
            return info;
        }

        /* Vast nummer van een naamproef, -1 als er al 64 zijn (dan elke keer opnieuw vergelijken). */
        int FilterBit(bool (*wanted)(const char*)) {
            static bool (*s_Filters[64])(const char*) = {};
            for (int i = 0; i < 64; i++) {
                if (s_Filters[i] == nullptr)
                    s_Filters[i] = wanted;
                if (s_Filters[i] == wanted)
                    return i;
            }
            return -1;
        }
    }

    bool RequestCreateActor(const char* name, const float pos[3], ActorHandle& handle, bool first) {
        return RequestCreateActorImpl(name, pos, &handle, nullptr, first);
    }

    bool RequestCreateEnemy(const char* name, const float pos[3], const EnemyGear& gear, ActorHandle& handle) {
        return RequestCreateActorImpl(name, pos, &handle, &gear);
    }

    bool ReadEnemyGear(std::uintptr_t actor, EnemyGear& out) {
        /*
         * Enemy (1.9.0) : +0x558 = RootAi. main+0x10c9b1c (RootAi*, SafeString* uit, const SafeString* sleutel) leest een
         * tekst uit MapUnitInstParams ; zo haalt het spel zelf EquipItem1.. op (main+0x57c8a8). "Default" = niet opgegeven.
         */
        constexpr std::size_t    EnemyRootAi = 0x558;
        constexpr std::uintptr_t GetMapUnitString = 0x10c9b1c;
        constexpr std::uintptr_t SafeStringVtableSlot = 0x1d66260;
        if (s_Offsets == nullptr || actor == 0)
            return false;
        const auto base = MainBase();
        const auto rootAi = Peek<std::uintptr_t>(actor + EnemyRootAi);
        const auto vtSlot = Peek<std::uintptr_t>(base + SafeStringVtableSlot);
        if (rootAi == 0 || vtSlot == 0)
            return false;
        struct SafeString {
            std::uintptr_t m_Vtable;
            const char*    m_Str;
        };
        out = EnemyGear {};
        for (int i = 0; i < EnemyGear::Items; i++) {
            const SafeString key { vtSlot + 0x10, GearKeys[i] };
            SafeString value { vtSlot + 0x10, "" };
            if (!reinterpret_cast<bool (*)(std::uintptr_t, SafeString*, const SafeString*)>(base + GetMapUnitString)(rootAi, &value, &key)
                || value.m_Str == nullptr)
                continue;
            const std::size_t length = strnlen(value.m_Str, EnemyGear::Length);
            if (length == 0 || length >= EnemyGear::Length || std::strcmp(value.m_Str, "Default") == 0)
                continue;
            std::memcpy(out.m_Items[i], value.m_Str, length + 1);
        }
        out.m_Known = true;
        return true;
    }

    bool RequestCreateActorAwake(const char* name, const float pos[3]) {
        return RequestCreateActorImpl(name, pos, nullptr);
    }

    std::uintptr_t FindActor(const char* name, const float pos[3], float radius, std::uintptr_t exclude) {
        if (s_ActorNameOffset == 0)
            return 0;
        std::uintptr_t found = 0;
        float best = radius * radius;
        ForEachActor([&](std::uintptr_t actor) {
            if (actor == exclude)
                return false;
            /* Eerst de afstand : bijna alles is te ver weg, en namen vergelijken kost meer. */
            float p[3];
            GetActorPos(actor, p);
            const float dx = p[0] - pos[0], dy = p[1] - pos[1], dz = p[2] - pos[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 <= best && std::strncmp(reinterpret_cast<const char*>(actor + s_ActorNameOffset), name, 63) == 0) {
                best = d2;
                found = actor;
            }
            return false;
        });
        return found;
    }

    std::uintptr_t FindActorByPrefix(const char* prefix, const float pos[3], float radius) {
        if (s_ActorNameOffset == 0 || prefix == nullptr)
            return 0;
        const std::size_t n = std::strlen(prefix);
        std::uintptr_t found = 0;
        float best = radius * radius;
        ForEachActor([&](std::uintptr_t actor) {
            if (std::strncmp(reinterpret_cast<const char*>(actor + s_ActorNameOffset), prefix, n) != 0)
                return false;
            float p[3];
            GetActorPos(actor, p);
            const float dx = p[0] - pos[0], dy = p[1] - pos[1], dz = p[2] - pos[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 <= best) {
                best = d2;
                found = actor;
            }
            return false;
        });
        return found;
    }

    void ForEachListedActor(bool (*fn)(const ActorInfo& info, void* user), void* user) {
        if (s_ActorNameOffset == 0)
            return;
        ForEachActor([&](std::uintptr_t actor) { return fn(InfoOf(actor), user); });
    }

    void ForEachNamedActor(bool (*wanted)(const char* name), bool (*fn)(const ActorInfo& info, void* user), void* user) {
        if (s_ActorNameOffset == 0)
            return;
        if (s_SnapshotFrame != s_Frame)
            TakeSnapshot();
        const int bit = FilterBit(wanted);
        for (int i = 0; i < s_SnapshotCount; i++) {
            const auto actor = s_Snapshot[i];
            if (s_Actors.Passes(s_SnapshotSlot[i], bit, wanted, reinterpret_cast<const char*>(actor + s_ActorNameOffset))
                && fn(InfoOf(actor), user))
                return;
        }
    }

    bool IsEnemyName(const char* name) { return std::strncmp(name, "Enemy_", 6) == 0; }

    namespace {
    /* Kaartobject van de acteur ; 0 : geen, 1 : hoort niet bij deze acteur. */
    std::uintptr_t MapObjectOf(std::uintptr_t actor) {
        /*
         * Decompilation zeldaret/botw 1.5.0 (third_party/botw) :
         * - actActor.h : Actor::mHashId +0x640 (verifie en 1.9.0, NOTES 5.6), Actor::mMapObject +0x7c8 ;
         * - mapObject.h : ksys::map::Object (0x70 octets, KSYS_CHECK_SIZE_NX150) : mRevivalGameDataFlagHash
         *   (gdt::FlagHandle) +0x48, mHashId +0x58 (champs ranges a la suite, MubinIter de 0x10 octets) ;
         * - gdtManager.h : FlagHandle = indice du drapeau booleen | prefixe << 24 (makeFlagHandle).
         * +0x7c8 n'est pas verifie en 1.9.0 : on ne garde l'objet que si son mHashId est celui de l'acteur.
         */
        constexpr std::uintptr_t Actor_HashId = 0x640, Actor_MapObject = 0x7c8;
        constexpr std::uintptr_t MapObject_Size = 0x70, MapObject_HashId = 0x58;
        if (actor == 0 || !CanRead(actor + Actor_MapObject, 8) || !CanRead(actor + Actor_HashId, 4))
            return 0;
        const auto hashId = Peek<std::uint32_t>(actor + Actor_HashId);
        const auto obj = Peek<std::uintptr_t>(actor + Actor_MapObject);
        if (hashId == 0 || !LooksLikeHeapPtr(obj) || !CanRead(obj, MapObject_Size))
            return 0;
        return Peek<std::uint32_t>(obj + MapObject_HashId) == hashId ? obj : 1;
    }
    }

    int GetActorRevivalFlagIndex(std::uintptr_t actor) {
        constexpr std::uintptr_t MapObject_Revival = 0x48;
        const auto obj = MapObjectOf(actor);
        if (obj <= 1)
            return obj == 0 ? -1 : -2;
        const auto handle = Peek<std::uint32_t>(obj + MapObject_Revival);
        if (handle == 0xffffffffu)
            return -3;
        return static_cast<int>(handle & 0xffffffu);
    }

    bool DeleteActor(std::uintptr_t actor) {
        if (s_Offsets == nullptr || s_Offsets->m_BaseProc_DeleteLater == 0 || actor == 0)
            return false;
        using DeleteLaterFn = bool (*)(std::uintptr_t proc, int reason);
        return reinterpret_cast<DeleteLaterFn>(MainBase() + s_Offsets->m_BaseProc_DeleteLater)(actor, 0);
    }

    bool ReloadMapActor(std::uintptr_t actor) {
        constexpr std::uint32_t MapObject_Unload = 0x200;
        const auto obj = MapObjectOf(actor);
        if (obj <= 1 || !DeleteActor(actor))
            return false;
        __atomic_fetch_or(reinterpret_cast<std::uint32_t*>(obj), MapObject_Unload, __ATOMIC_SEQ_CST);
        return true;
    }

    void KeepMapActor(std::uintptr_t actor) {
        /* Tekenen, weghalen (bit 7), weghalen : afstanden in het kwadraat, oplopend (main+0x152a3f8). Alleen ruimer, nooit krapper. */
        constexpr std::uintptr_t Actor_Distances = 0x424;
        constexpr float Keep[3] = { 250.0f, 260.0f, 270.0f };
        if (MapObjectOf(actor) <= 1)
            return;
        auto* distances = reinterpret_cast<float*>(actor + Actor_Distances);
        for (int i = 0; i < 3; i++)
            if (distances[i] < Keep[i] * Keep[i])
                distances[i] = Keep[i] * Keep[i];
    }

    namespace {
        constexpr std::uintptr_t Lod_State = 0x8, Lod_Options = 0x14, Lod_Timer = 0x60;
        constexpr std::uint32_t State_Paused = 0x40, Option_MayPause = 0x40;

        /* De LOD-stand van een levende acteur, 0 als die er niet (meer) is. */
        std::uintptr_t LodOf(std::uintptr_t actor) {
            constexpr std::uintptr_t Actor_Lod = 0x598, Lod_Actor = 0x30;
            /* Alleen slapend (0) of wakker (1) : bij het opruimen geeft het spel de LOD-stand eerst vrij en wist hij daarna pas de
               verwijzing (main+0x1520710). Daarom ook nakijken of de stand nog van deze acteur is. */
            const int state = GetActorState(actor);
            if ((state != 0 && state != 1) || !CanRead(actor + Actor_Lod, 8))
                return 0;
            const auto lod = Peek<std::uintptr_t>(actor + Actor_Lod);
            if (!LooksLikeHeapPtr(lod) || !CanRead(lod, 0x80) || Peek<std::uintptr_t>(lod + Lod_Actor) != actor)
                return 0;
            return lod;
        }
    }

    bool KeepCalculating(std::uintptr_t actor, bool* mayPause) {
        const auto lod = LodOf(actor);
        if (lod == 0)
            return false;
        const auto before = __atomic_fetch_and(reinterpret_cast<std::uint32_t*>(lod + Lod_Options), ~Option_MayPause, __ATOMIC_SEQ_CST);
        if (mayPause != nullptr && (before & Option_MayPause) != 0)
            *mayPause = true;
        __atomic_fetch_and(reinterpret_cast<std::uint32_t*>(lod + Lod_State), ~State_Paused, __ATOMIC_SEQ_CST);
        *reinterpret_cast<float*>(lod + Lod_Timer) = 0.0f;
        return true;
    }

    void AllowPause(std::uintptr_t actor) {
        if (const auto lod = LodOf(actor); lod != 0)
            __atomic_fetch_or(reinterpret_cast<std::uint32_t*>(lod + Lod_Options), Option_MayPause, __ATOMIC_SEQ_CST);
    }

    bool WakeMapActor(std::uintptr_t actor) {
        constexpr std::uintptr_t WakeUp = 0x15161dc; /* BaseProc::wakeUp(reden) */
        constexpr std::uintptr_t Actor_State = 0x64, Actor_Flags = 0x524;
        constexpr std::uint32_t Flag_SkipDistance = 0x80;
        constexpr std::uint32_t MapObject_NotNearPlayer = 0x400000; /* "niet voor de neus van de speler verschijnen" */
        const auto obj = MapObjectOf(actor);
        if (s_Offsets == nullptr || obj <= 1 || Peek<std::uint8_t>(actor + Actor_State) != 0)
            return false;
        KeepMapActor(actor);
        __atomic_fetch_and(reinterpret_cast<std::uint32_t*>(obj), ~MapObject_NotNearPlayer, __ATOMIC_SEQ_CST);
        __atomic_fetch_or(reinterpret_cast<std::uint32_t*>(actor + Actor_Flags), Flag_SkipDistance, __ATOMIC_SEQ_CST);
        reinterpret_cast<void (*)(std::uintptr_t, int)>(MainBase() + WakeUp)(actor, 0);
        return true;
    }

    bool RemoveMapActor(std::uintptr_t actor) {
        constexpr std::uintptr_t PlacementMgr = 0x1e954e8;
        constexpr std::uintptr_t SetObjDrawEnabled = 0x1541844, DisableObjStaticCompound = 0x15417fc;
        const auto obj = MapObjectOf(actor);
        if (!DeleteActor(actor))
            return false;
        const auto mgr = Peek<std::uintptr_t>(MainBase() + PlacementMgr);
        if (obj > 1 && mgr != 0) {
            reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t, bool)>(MainBase() + SetObjDrawEnabled)(mgr, obj, false);
            reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t)>(MainBase() + DisableObjStaticCompound)(mgr, obj);
        }
        return true;
    }

    bool ActorListComplete() { return s_SnapshotComplete; }

    int ListedActorCount() {
        int n = 0;
        ForEachActor([&](std::uintptr_t) {
            n++;
            return false;
        });
        return n;
    }

    bool IsActorListed(std::uintptr_t actor) {
        if (s_SnapshotFrame != s_Frame)
            TakeSnapshot();
        if (s_Actors.Sure())
            return s_Actors.Listed(actor);
        bool listed = false;
        ForEachActor([&](std::uintptr_t a) {
            listed = (a == actor);
            return listed;
        });
        return listed;
    }

    namespace {
        bool ComputeWorldReadyNow(PlayerState& st) {
            if (!ReadPlayer(st) || st.m_PlayerActor == 0
                || (st.m_Pos[0] == 0.0f && st.m_Pos[1] == 0.0f && st.m_Pos[2] == 0.0f))
                return false;
            /* L'acteur du joueur doit figurer dans la liste d'ActorCreator (mesure : il y
               est en jeu, « GameROMPlayer », et la liste est vide pendant un chargement)
               et etre a l'etat Calc (BaseProc::mState a +0x64 = 1). */
            if (!IsActorListed(st.m_PlayerActor))
                return false;
            return Peek<std::uint8_t>(st.m_PlayerActor + 0x64) == 1;
        }

        /*
         * Een laadscherm na een wereld. Onze eigen modellen (Coop..., nooit van de kaart) moeten dan weg : met een pop die er
         * nog stond bleef het laden na een Game Over hangen (proef mk1, NOTES 5.50). Elke module ruimt zijn eigen modellen op ;
         * wat er na een paar beelden nog staat (vergeten kopie, of net klaar toen het laden begon) wissen we hier.
         * Daarna af en toe een regel : waar wacht het spel op, en loopt het nog (traag of vast) ?
         */
        void WatchLoading(bool ready, const PlayerState& player) {
            constexpr std::uint32_t FirstSweep = 4, SweepEvery = 60;
            constexpr std::uint64_t LogMs = 15000;
            constexpr int MaxLogs = 24; /* 6 minuten, daarna stil (ook op het titelscherm) */
            constexpr int State_Calc = 1, State_Sleep = 2;
            static bool s_Seen = false;
            static std::uint32_t s_Frames = 0;
            static std::uint64_t s_Since = 0, s_LogAt = 0;
            static int s_Logs = 0;
            if (ready) {
                s_Seen = true;
                s_Frames = 0;
                return;
            }
            if (!s_Seen)
                return; /* opstarten : er is nog niets van ons */
            const std::uint64_t now = coop::clock::NowMs();
            if (s_Frames++ == 0) {
                s_Since = now;
                s_LogAt = now + LogMs;
                s_Logs = 0;
            }
            if (s_Frames % SweepEvery == FirstSweep)
                ForEachActor([](std::uintptr_t actor) {
                    const int state = GetActorState(actor);
                    if ((state == State_Calc || state == State_Sleep) && std::strncmp(GetActorName(actor), "Coop", 4) == 0) {
                        const bool ok = DeleteActor(actor);
                        if (s_Logs < MaxLogs)
                            Logging.Log("[botw-coop] laden : \"%.63s\" van ons stond er nog (beeld %u, stand %d), %s", GetActorName(actor), s_Frames,
                                state, ok ? "weggehaald" : "weghalen geweigerd");
                    }
                    return false;
                });
            if (now < s_LogAt || s_Logs >= MaxLogs)
                return;
            s_LogAt = now + LogMs;
            s_Logs++;
            int actors = 0, ours = 0;
            ForEachActor([&](std::uintptr_t actor) {
                actors++;
                ours += std::strncmp(GetActorName(actor), "Coop", 4) == 0;
                return false;
            });
            Logging.Log("[botw-coop] laden : al %lu ms bezig, %u beelden, %d acteurs (%d van ons), Link %s, stand %d, op (%.1f, %.1f, %.1f), pauzeredenen %x",
                now - s_Since, s_Frames, actors, ours, player.m_PlayerActor == 0 ? "is er niet" : IsActorListed(player.m_PlayerActor) ? "is er" : "staat niet in de lijst",
                GetActorState(player.m_PlayerActor), static_cast<double>(player.m_Pos[0]), static_cast<double>(player.m_Pos[1]),
                static_cast<double>(player.m_Pos[2]), PauseReasons());
        }
    }

    std::uint32_t GetActorId(std::uintptr_t actor) {
        return actor == 0 || s_ActorNameOffset != 0x1c ? 0 : Peek<std::uint32_t>(actor + 0x60);
    }

    int GetActorState(std::uintptr_t actor) {
        /* BaseProc (actBaseProc.h) : mName (FixedSafeString<64>, +0x08..+0x60), mId (+0x60), mState (+0x64).
           Coherent avec le tampon du nom mesure a +0x1c. */
        if (actor == 0 || s_ActorNameOffset != 0x1c)
            return -1;
        return Peek<std::uint8_t>(actor + 0x64);
    }

    namespace {
    bool RequestCreateActorImpl(const char* name, const float pos[3], ActorHandle* handle, const EnemyGear* gear, bool first) {
        if (s_Offsets == nullptr)
            return false;

        const auto base = MainBase();
        const auto creator = *reinterpret_cast<const std::uintptr_t*>(base + s_Offsets->m_ActorCreatorInstancePtr);
        const auto heapMgr = *reinterpret_cast<const std::uintptr_t*>(base + s_Offsets->m_BaseProcHeapMgrInstancePtr);
        if (creator == 0 || heapMgr == 0)
            return false;

        using GetHeapFn = void* (*)(std::uintptr_t heapMgr);
        using RequestFn = bool (*)(std::uintptr_t creator, const char* name, void* heap, ActorHandle* handle,
                                   InstParamPack* params, void* mapObject, int taskLaneId);

        void* heap = reinterpret_cast<GetHeapFn>(base + s_Offsets->m_BaseProcHeapMgr_GetHeap)(heapMgr);
        if (heap == nullptr)
            return false;

        /* Parametre "@P" : position de creation (InstParamPack::Buffer::addPosition). */
        static const char keyPosition[] = "@P";
        InstParamPack pack {};
        if (!PackAdd(pack, keyPosition, ParamType_Vec3, pos, sizeof(float) * 3))
            return false;
        /* Zo geeft het spel zelf wapens mee aan een vijand die het laat opduiken. Past er een niet, dan zonder. */
        for (int i = 0; gear != nullptr && i < EnemyGear::Items; i++)
            if (std::strcmp(gear->m_Items[i], "None") != 0)
                PackAdd(pack, GearKeys[i], ParamType_String, gear->m_Items[i], std::strlen(gear->m_Items[i]) + 1);

        /* Memes arguments que la creation de FldObj_ShootingStar par le jeu :
           pas d'objet de carte, file de taches 1 (2 : voorrang, zie game.hpp). */
        return reinterpret_cast<RequestFn>(base + s_Offsets->m_ActorCreator_RequestCreateActor)(
            creator, name, heap, handle, &pack, nullptr, first ? 2 : 1);
    }
    }

    int GetHandleStatus(const ActorHandle& handle) {
        if (handle.m_Unit == 0)
            return -1;
        return static_cast<int>(*reinterpret_cast<const std::uint32_t*>(handle.m_Unit + Unit_Status));
    }

    std::uintptr_t ReleaseAndWakeActor(ActorHandle& handle) {
        if (s_Offsets == nullptr || handle.m_Unit == 0 || GetHandleStatus(handle) != UnitStatus_Ready)
            return 0;
        /* BaseProcHandle {mUnit, mFailed} = ActorHandle (NOTES 1 septies). Fil du jeu. */
        using ReleaseFn = std::uintptr_t (*)(ActorHandle* handle);
        return reinterpret_cast<ReleaseFn>(MainBase() + s_Offsets->m_BaseProcHandle_ReleaseAndWakeProc)(&handle);
    }

    std::uintptr_t ReleaseAndWakeIceBlock(ActorHandle& handle, const float mtx[12]) {
        if (s_Offsets == nullptr)
            return 0;
        const auto actor = GetReadyActor(handle);
        if (actor == 0)
            return 0;
        // En 1.9.0, IceMakerMgr appelle cette routine juste avant releaseAndWakeProc
        // (main+0xb2e4ac). Elle initialise les matrices courante et de placement.
        constexpr std::uintptr_t SetInitialTransform = 0x152261c;
        using SetTransformFn = void (*)(std::uintptr_t actor, const float* mtx, const float* scale);
        reinterpret_cast<SetTransformFn>(MainBase() + SetInitialTransform)(actor, mtx, nullptr);
        return ReleaseAndWakeActor(handle);
    }

    void CancelActorRequest(ActorHandle& handle) {
        if (s_Offsets == nullptr || handle.m_Unit == 0)
            return;
        /* BaseProcHandle::deleteProc : main 1.9.0, transmet l'unite et la poignee a
           0x1516940 (meme verrou et deleteLater que la decompilation), puis efface la poignee. */
        constexpr std::uintptr_t DeleteProc = 0x1516908;
        using DeleteProcFn = void (*)(ActorHandle*);
        reinterpret_cast<DeleteProcFn>(MainBase() + DeleteProc)(&handle);
    }

    std::uintptr_t GetReadyActor(const ActorHandle& handle) {
        if (handle.m_Unit == 0 || GetHandleStatus(handle) != UnitStatus_Ready)
            return 0;
        return *reinterpret_cast<const std::uintptr_t*>(handle.m_Unit + Unit_Proc);
    }

    void GetActorPos(std::uintptr_t actor, float out[3]) {
        const auto* m = reinterpret_cast<const float*>(actor + Actor_Mtx);
        out[0] = m[3];
        out[1] = m[7];
        out[2] = m[11];
    }

    void SetActorPos(std::uintptr_t actor, const float pos[3]) {
        auto* m = reinterpret_cast<float*>(actor + Actor_Mtx);
        m[3] = pos[0];
        m[7] = pos[1];
        m[11] = pos[2];
    }

    void GetActorMtx(std::uintptr_t actor, float out[12]) {
        std::memcpy(out, reinterpret_cast<const void*>(actor + Actor_Mtx), sizeof(float) * 12);
    }

    void SetActorMtx(std::uintptr_t actor, const float mtx[12]) {
        std::memcpy(reinterpret_cast<void*>(actor + Actor_Mtx), mtx, sizeof(float) * 12);
    }

    /*
     * Deplacement par la physique. Actor::mMainBody (+0x190, actActor.h) est un
     * ksys::phys::RigidBody ; son MotionAccessor (physRigidBody.h : +0xb8 d'apres
     * la taille 0xD0 de la classe) a des methodes virtuelles setTransform (indice 2)
     * et setPosition (indice 3) apres les deux de SEAD_RTTI_BASE (physMotionAccessor.h).
     * Controle avant appel : MotionAccessor::mBody (+0x8) doit pointer sur le corps,
     * et la vtable doit etre dans le module main.
     */
    int SetActorBodyTransform(std::uintptr_t actor, const float mtx[12]) {
        constexpr std::size_t Actor_MainBody = 0x190;
        constexpr std::size_t Body_MotionAccessor = 0xb8;
        const auto body = Peek<std::uintptr_t>(actor + Actor_MainBody);
        if (!LooksLikeHeapPtr(body))
            return -1;
        const auto accessor = Peek<std::uintptr_t>(body + Body_MotionAccessor);
        if (!LooksLikeHeapPtr(accessor))
            return -2;
        if (Peek<std::uintptr_t>(accessor + 0x8) != body)
            return -3;
        const auto vtable = Peek<std::uintptr_t>(accessor);
        const auto& info = exl::util::GetMainModuleInfo();
        if (vtable < info.m_Total.m_Start || vtable >= info.m_Total.m_Start + info.m_Total.m_Size)
            return -4;
        const auto fn = Peek<std::uintptr_t>(vtable + 2 * sizeof(std::uintptr_t));
        if (fn < info.m_Text.m_Start || fn >= info.m_Text.m_Start + info.m_Text.m_Size)
            return -5;
        using SetTransformFn = void (*)(std::uintptr_t self, const float* mtx, bool propagate);
        reinterpret_cast<SetTransformFn>(fn)(accessor, mtx, true);
        return 0;
    }

    bool SetActorBodyVelocity(std::uintptr_t actor, const float velocity[3]) {
        /* MotionAccessor, plek 10 en 13 : (hkVector4*, epsilon) voor de lineaire en de draaisnelheid ; zo roept het spel ze
           achter elkaar aan in main+0x12d4e18. */
        const auto body = Peek<std::uintptr_t>(actor + 0x190);
        if (!LooksLikeHeapPtr(body))
            return false;
        const auto accessor = Peek<std::uintptr_t>(body + 0xb8);
        if (!LooksLikeHeapPtr(accessor) || Peek<std::uintptr_t>(accessor + 0x8) != body)
            return false;
        const auto vtable = Peek<std::uintptr_t>(accessor);
        const auto& info = exl::util::GetMainModuleInfo();
        if (vtable < info.m_Total.m_Start || vtable >= info.m_Total.m_Start + info.m_Total.m_Size)
            return false;
        alignas(16) const float linear[4] = { velocity[0], velocity[1], velocity[2], 0.0f };
        alignas(16) const float angular[4] = {};
        using SetVelocityFn = void (*)(std::uintptr_t self, const float* v, float epsilon);
        const std::pair<std::size_t, const float*> calls[] = { { 10, linear }, { 13, angular } };
        for (const auto& [slot, v] : calls) {
            const auto fn = Peek<std::uintptr_t>(vtable + slot * sizeof(std::uintptr_t));
            if (fn < info.m_Text.m_Start || fn >= info.m_Text.m_Start + info.m_Text.m_Size)
                return false;
            reinterpret_cast<SetVelocityFn>(fn)(accessor, v, 0.00001f);
        }
        return true;
    }

    /*
     * NOTES 6.23 : type de mouvement du corps principal (0 Dynamic, 1 Fixed, 2 Keyframed, 3 Unknown ; physDefines.h).
     * main+0x12d2830 est RigidBody::getMotionType en 1.9.0 : meme code que la decomp (physRigidBody.cpp), drapeaux
     * mMotionFlags a +0x6c (bits Dynamic 1<<2, Keyframed 1<<3, Fixed 1<<4), sinon mRigidBodyAccessor (+0xa0).
     * RemoteBomb::calc_ (main+0xa20860) l'appelle sur Actor::mMainBody (+0x190) et compare a 2. -1 sans corps.
     */
    int GetActorMotionType(std::uintptr_t actor) {
        constexpr std::size_t Actor_MainBody = 0x190;
        constexpr std::uintptr_t GetMotionType = 0x12d2830;
        if (actor == 0 || !CanReadMemory(actor + Actor_MainBody, 8))
            return -1;
        const auto body = Peek<std::uintptr_t>(actor + Actor_MainBody);
        if (!LooksLikeHeapPtr(body) || !CanReadMemory(body, 0xc0))
            return -1;
        /* Meme controle que SetActorBodyTransform : MotionAccessor (+0xb8) dont mBody revient sur le corps. */
        const auto accessor = Peek<std::uintptr_t>(body + 0xb8);
        if (!LooksLikeHeapPtr(accessor) || !CanReadMemory(accessor, 0x10) || Peek<std::uintptr_t>(accessor + 0x8) != body)
            return -1;
        return reinterpret_cast<int (*)(std::uintptr_t)>(MainBase() + GetMotionType)(body);
    }

    /*
     * Slapen en vaststaan (disassembly 1.9.0). RigidBody : vlaggen +0x68 (bit 0 sensor, bit 3 in de wereld, bit 18 vast door
     * Stasis), hkpRigidBody +0x78, en daarvan het eiland +0x128 (byte +0x32, bit 2 : actief ; zo leest hkpEntity::activate
     * main+0x113f4c het). RigidBody::setMotionFlag is main+0x12d20f4 ; vlag 0x20000 laat main+0x12d78e8 activate aanroepen,
     * en zo eindigt ook het loslaten van Magnesis (main+0xb98de0). Een nieuwe plek alleen (vlag 0x20) maakt niet wakker.
     */
    BodyState ReadActorBody(std::uintptr_t actor) {
        BodyState s;
        s.m_Motion = GetActorMotionType(actor);
        if (s.m_Motion < 0)
            return s;
        const auto body = Peek<std::uintptr_t>(actor + 0x190);
        s.m_Fixed = (Peek<std::uint32_t>(body + 0x68) & 0x40000u) != 0;
        const auto hk = Peek<std::uintptr_t>(body + 0x78);
        if (!LooksLikeHeapPtr(hk) || !CanReadMemory(hk + 0x128, 8))
            return s;
        const auto island = Peek<std::uintptr_t>(hk + 0x128);
        s.m_Awake = LooksLikeHeapPtr(island) && CanReadMemory(island + 0x32, 1) && (Peek<std::uint8_t>(island + 0x32) & 4u) != 0;
        return s;
    }

    bool WakeActorBody(std::uintptr_t actor) {
        if (GetActorMotionType(actor) != 0)
            return false;
        const auto body = Peek<std::uintptr_t>(actor + 0x190);
        if ((Peek<std::uint32_t>(body + 0x68) & 0x9u) != 0x8u) /* in de wereld en geen sensor */
            return false;
        reinterpret_cast<void (*)(std::uintptr_t, std::uint32_t)>(MainBase() + 0x12d20f4)(body, 0x20000u);
        return true;
    }

    /*
     * Stasis zet de lichamen elk beeld vast in Actor::calc (main+0x151f1a8 : main+0x12f7cb0(+0x578, true)) zolang bit 6 van
     * +0x518 aan is, maar maakt ze daar niet los. Dat doet alleen het eindbericht 0x3000004 (main+0x1524398), dezelfde drie
     * stappen als hier. Blijft het vast, dan doet ook de bewaarde stoot niets.
     */
    bool ReleaseActorBodies(std::uintptr_t actor) {
        if (actor == 0 || !CanReadMemory(actor + 0x578, 8))
            return false;
        const auto set = Peek<std::uintptr_t>(actor + 0x578);
        if (!LooksLikeHeapPtr(set))
            return false;
        reinterpret_cast<void (*)(std::uintptr_t, bool)>(MainBase() + 0x12f7cb0)(set, false);
        reinterpret_cast<void (*)(std::uintptr_t)>(MainBase() + 0x1524494)(actor);
        if (GetActorMotionType(actor) >= 0)
            reinterpret_cast<void (*)(std::uintptr_t, bool)>(MainBase() + 0x12d7654)(Peek<std::uintptr_t>(actor + 0x190), true);
        return true;
    }

    /*
     * Fait exploser une bombe de la tablette (acteur RemoteBomb*) comme le jeu (NOTES 6.04).
     * Trouve dans main 1.9.0 (capstone, image build/dumps/main_1.9.0.bin) :
     * - fabrique d'IA « RemoteBomb » : entree {crc32("RemoteBomb") = be97cd51, fonction} a main+0x1cb8ab0, fonction
     *   main+0xb7eee8 (new 0x1a8 octets, puis constructeur main+0xa202fc) ; le constructeur pose la table virtuelle
     *   main+0x1c875f0 (uking::ai::RemoteBomb) ;
     * - main+0xa20ab4, 144 octets comme uking::ai::RemoteBomb::changeToExplodeChild en 1.5.0 (decomp botw,
     *   data/uking_functions.csv) : finit par Ai::changeChild(this, "爆発", nullptr) apres avoir prepare l'acteur.
     * Decomp : Actor::mRootAi a +0x558 ; ActionBase::getCurrentChild est la 26e virtuelle. L'IA courante de la racine
     * d'une bombe est son IA « Root » (classe RemoteBomb, RemoteBomb.baiprog) ; sa table virtuelle est verifiee avant
     * l'appel. Retour : 0 fait, <0 refus. Fil du jeu.
     */
    /*
     * Bombe en train d'exploser : bit 0x20 du mot a acteur+0x518, pose par RemoteBomb::changeToExplodeChild
     * (main+0xa20ab4) et par BombExplode::enter_ (main+0x60af30), desassembles en 1.9.0 (NOTES 6.05). La bombe ne
     * disparait qu'a la fin de sa sequence d'explosion (~51 images), ce bit la voit des le debut.
     */
    bool IsRemoteBombExploding(std::uintptr_t actor) {
        if (actor == 0 || !CanReadMemory(actor + 0x518, 4))
            return false;
        return (Peek<std::uint32_t>(actor + 0x518) & 0x20u) != 0;
    }

    std::uint32_t RemoteBombFlags(std::uintptr_t actor) {
        if (actor == 0 || !CanReadMemory(actor + 0x518, 4))
            return 0xffffffffu;
        return Peek<std::uint32_t>(actor + 0x518);
    }

    namespace {
        /* IA « Root » (classe RemoteBomb) d'une bombe, table virtuelle verifiee (voir ExplodeRemoteBomb). 0 sinon, *rc
           dit pourquoi. */
        std::uintptr_t RemoteBombAi(std::uintptr_t actor, int* rc) {
            constexpr std::size_t Actor_RootAi = 0x558;
            constexpr int Slot_GetCurrentChild = 26;
            constexpr std::uintptr_t RemoteBombAiVtable = 0x1c875f0;
            *rc = -1;
            if (s_Offsets == nullptr || actor == 0)
                return 0;
            const auto& info = exl::util::GetMainModuleInfo();
            const auto inMain = [&](std::uintptr_t p) { return p >= info.m_Total.m_Start && p < info.m_Total.m_Start + info.m_Total.m_Size; };
            const auto inText = [&](std::uintptr_t p) { return p >= info.m_Text.m_Start && p < info.m_Text.m_Start + info.m_Text.m_Size; };
            *rc = -2;
            const auto root = Peek<std::uintptr_t>(actor + Actor_RootAi);
            if (!LooksLikeHeapPtr(root))
                return 0;
            *rc = -3;
            const auto rootVt = Peek<std::uintptr_t>(root);
            if (!inMain(rootVt))
                return 0;
            *rc = -4;
            const auto getChild = Peek<std::uintptr_t>(rootVt + Slot_GetCurrentChild * sizeof(std::uintptr_t));
            if (!inText(getChild))
                return 0;
            *rc = -5;
            const auto ai = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(getChild)(root);
            if (!LooksLikeHeapPtr(ai))
                return 0;
            *rc = -6; /* pas l'IA RemoteBomb (autre etat de l'IA racine) : on ne touche a rien */
            if (Peek<std::uintptr_t>(ai) != MainBase() + RemoteBombAiVtable)
                return 0;
            *rc = 0;
            return ai;
        }
    }

    /*
     * NOTES 6.22 : explosion « par la tablette ». Desassemblage de RemoteBomb::calc_ (main+0xa20860) en 1.9.0 : si
     * l'octet AI+0xc8 est pose (ou main+0xaae620(acteur)), il cherche la forme chimique « bomb » de l'acteur
     * (acteur+0x6a8, Actor::mChemical dans la decomp ; main+0x117e3d8), l'allume (main+0xba6d60/0xba6e40, puis
     * main+0x10f1c98 qui pose 4 en forme+0xc1), puis passe a « 爆発予約 » (changeToExplosionReserved, main+0xa20748) ;
     * quand l'octet forme+0xc0 vaut 4, il appelle changeToExplodeChild. AI+0xc8 est mis a zero par le constructeur
     * (main+0xa203a0) et se trouve dans le recepteur de messages a AI+0x98 que handleMessage_ (main+0xa20ba8) consulte
     * pour la detonation (message 0x0800000a envoye par main+0xb3b66c, detonateRemoteBomb de la tablette). La sphere
     * visible de loin est l'effet chimique (cle ELink "Chemical_Explosion", NOTES 6.21). Retour : 0 fait, <0 refus.
     */
    int DetonateRemoteBomb(std::uintptr_t actor) {
        constexpr std::size_t Ai_DetonateRequested = 0xc8;
        int rc = 0;
        const std::uintptr_t ai = RemoteBombAi(actor, &rc);
        if (ai == 0)
            return rc;
        if (!CanReadMemory(ai + Ai_DetonateRequested, 1))
            return -7;
        *reinterpret_cast<volatile std::uint8_t*>(ai + Ai_DetonateRequested) = 1;
        return 0;
    }

    /*
     * NOTES 6.29. Trouve dans main 1.9.0 (fabriques d'IA et d'actions, entrees {crc32(nom), fonction}) :
     * - IA « SwitchTorch » : entree a main+0x1cb97f0, fabrique main+0xb81d48, constructeur main+0xa89030, table virtuelle
     *   main+0x1c95238 ;
     * - actions « Off » (main+0x1caed30 -> main+0xb5ca30 -> constructeur main+0x70559c, table main+0x1c1a5c8) et « On »
     *   (main+0x1cb2850 -> main+0xb69728 -> constructeur main+0x705a58, table main+0x1c1a800) ;
     * - Ai::getCurrentChild (26e virtuelle, main+0x15377d0) : index de l'enfant courant (u16) a +0x1c (0xffff aucun),
     *   nombre d'enfants (u32) a +0x28, tableau d'enfants a +0x30.
     * SwitchTorch.baiprog (SwitchCandlestick.sbactorpack) : enfants « オフ » (Off), « オフ待機 » (DummyAction), « オン » (On),
     * « オン待機 » (DummyAction), indices 2 a 5 du programme, dans cet ordre. On verifie que l'enfant 0 est bien Off et
     * l'enfant 2 bien On ; la torche est allumee quand l'enfant courant est 2 ou 3.
     */
    /*
     * NOTES 6.35. Interrupteurs a IA On/Off. Programmes d'IA (RomFS 1.9.0) : SwitchHit, SwitchHitOnce, SwitchTimer (et
     * DgnObj_SwitchTarget_A, SwitchTilt) : racine BasicStatusRoot -> « 通常 » avec quatre enfants オフ (Off), オフ待機,
     * オン (On), オン待機 ; SwitchTimeLimited : racine a deux enfants オフ (Off), オン (On). Tables virtuelles des actions
     * Off main+0x1c1a5c8 et On main+0x1c1a800 (6.29). Ai::changeChild(nom) main+0x15375d4 cherche l'index du nom
     * (main+0x1537158) puis appelle main+0x1537200(ai, index, params) ; RemoteBomb::changeToExplodeChild l'appelle avec
     * params nul (main+0xa20b20..0xa20b40).
     */
    namespace {
        constexpr std::uintptr_t OnOff_OffVtable = 0x1c1a5c8, OnOff_OnVtable = 0x1c1a800, Ai_ChangeChildIdx = 0x1537200;
        /* IA SwitchHit (constructeur main+0xa8781c). Na een klap zet het spel AI+0x40 op 0 (main+0xa87c48 en 0xa87c5c) en telt
           hij daar tot WaitTime (16 beelden) : zolang doen klappen niets (main+0xa87910). */
        constexpr std::uintptr_t SwitchHitVtable = 0x1c948f0, SwitchHit_Elapsed = 0x40;
    }

    int GetOnOffSwitch(std::uintptr_t actor, std::uintptr_t* outAi, int* onIdx, int* offIdx) {
        constexpr std::size_t Actor_RootAi = 0x558;
        constexpr int Slot_GetCurrentChild = 26;
        constexpr std::size_t Ai_ChildIdx = 0x1c, Ai_ChildCount = 0x28, Ai_Children = 0x30;
        *outAi = 0;
        *onIdx = *offIdx = -1;
        if (s_Offsets == nullptr || actor == 0 || !CanReadMemory(actor + Actor_RootAi, 8))
            return -1;
        const auto& info = exl::util::GetMainModuleInfo();
        const auto inMain = [&](std::uintptr_t p) { return p >= info.m_Total.m_Start && p < info.m_Total.m_Start + info.m_Total.m_Size; };
        const auto inText = [&](std::uintptr_t p) { return p >= info.m_Text.m_Start && p < info.m_Text.m_Start + info.m_Text.m_Size; };
        std::uintptr_t ai = Peek<std::uintptr_t>(actor + Actor_RootAi);
        for (int depth = 0; depth < 4; depth++) {
            if (!LooksLikeHeapPtr(ai) || !CanReadMemory(ai, 0x38))
                return -2;
            const auto vt = Peek<std::uintptr_t>(ai);
            if (!inMain(vt))
                return -3;
            const auto count = Peek<std::uint32_t>(ai + Ai_ChildCount);
            const auto children = Peek<std::uintptr_t>(ai + Ai_Children);
            if (count >= 2 && count <= 16 && LooksLikeHeapPtr(children) && CanReadMemory(children, count * sizeof(std::uintptr_t))) {
                int on = -1, off = -1;
                for (std::uint32_t i = 0; i < count; i++) {
                    const auto c = Peek<std::uintptr_t>(children + i * sizeof(std::uintptr_t));
                    if (!LooksLikeHeapPtr(c) || !CanReadMemory(c, 8))
                        continue;
                    const auto cvt = Peek<std::uintptr_t>(c);
                    if (cvt == MainBase() + OnOff_OnVtable && on < 0)
                        on = static_cast<int>(i);
                    else if (cvt == MainBase() + OnOff_OffVtable && off < 0)
                        off = static_cast<int>(i);
                }
                if (on >= 0 && off >= 0) {
                    const auto idx = Peek<std::uint16_t>(ai + Ai_ChildIdx);
                    *outAi = ai;
                    *onIdx = on;
                    *offIdx = off;
                    if (idx >= count)
                        return -9; /* pas encore d'enfant */
                    /* Disposition a quatre enfants (Off, attente Off, On, attente On) ou a deux (Off, On). */
                    if (count == 4 && off == 0 && on == 2)
                        return idx >= 2 ? 1 : 0;
                    if (count == 2)
                        return idx == static_cast<std::uint16_t>(on) ? 1 : 0;
                    return -10; /* disposition inconnue : on ne devine pas */
                }
            }
            const auto getChild = Peek<std::uintptr_t>(vt + Slot_GetCurrentChild * sizeof(std::uintptr_t));
            if (!inText(getChild))
                return -4;
            ai = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(getChild)(ai);
        }
        return -5;
    }

    bool SetOnOffSwitch(std::uintptr_t ai, int idx) {
        constexpr std::size_t Ai_ChildCount = 0x28, Ai_Children = 0x30;
        if (s_Offsets == nullptr || ai == 0 || idx < 0 || !CanReadMemory(ai, 0x38))
            return false;
        const auto count = Peek<std::uint32_t>(ai + Ai_ChildCount);
        const auto children = Peek<std::uintptr_t>(ai + Ai_Children);
        if (static_cast<std::uint32_t>(idx) >= count || count > 16 || !LooksLikeHeapPtr(children)
            || !CanReadMemory(children, count * sizeof(std::uintptr_t)))
            return false;
        const auto c = Peek<std::uintptr_t>(children + static_cast<std::size_t>(idx) * sizeof(std::uintptr_t));
        if (!LooksLikeHeapPtr(c) || !CanReadMemory(c, 8))
            return false;
        const auto cvt = Peek<std::uintptr_t>(c);
        if (cvt != MainBase() + OnOff_OnVtable && cvt != MainBase() + OnOff_OffVtable)
            return false;
        reinterpret_cast<void (*)(std::uintptr_t, std::uint32_t, void*)>(MainBase() + Ai_ChangeChildIdx)(ai,
            static_cast<std::uint32_t>(idx), nullptr);
        /* Zelfde pauze als na een echte klap : de kopie van de bom van de partner ontploft hier net zo goed en zette hem anders
           meteen weer terug. */
        if (Peek<std::uintptr_t>(ai) == MainBase() + SwitchHitVtable && CanReadMemory(ai, 0x48))
            *reinterpret_cast<volatile float*>(ai + SwitchHit_Elapsed) = 0.0f;
        return true;
    }

    /*
     * SwitchTimeLimited : IsTimedSwitch, ReadTimedSwitchInput en HoldTimedSwitch komen uit botw-coop, commit 3d183ec.
     * Copyright (c) 2026 dorianskyfr (MIT). Op onze 1.9.0 nagelezen : de AI (main+0xa88ab8) vraagt main+0x120f8f0 of er
     * iets op de schakelaar staat en zet dan de verstreken tijd (AI+0x40) op 0 ; daarna telt hij tot WaitTime.
     */
    namespace {
        constexpr std::uintptr_t TimedSwitchVtable = 0x1c94ff8;
        constexpr std::uintptr_t TimedSwitchInput = 0x120f8f0;
        constexpr std::size_t TimedSwitchElapsed = 0x40;

        bool IsTimedSwitch(std::uintptr_t actor, std::uintptr_t ai) {
            return s_Offsets && LooksLikeHeapPtr(actor) && LooksLikeHeapPtr(ai)
                && CanReadMemory(ai, 0x48) && Peek<std::uintptr_t>(ai) == MainBase() + TimedSwitchVtable
                && Peek<std::uintptr_t>(ai + 8) == actor && Peek<std::uint32_t>(ai + 0x28) == 2;
        }
    }

    int ReadTimedSwitchInput(std::uintptr_t actor, std::uintptr_t ai) {
        if (!IsTimedSwitch(actor, ai) || !CanReadMemory(actor + 0x7c8, sizeof(std::uintptr_t)))
            return -1;
        return reinterpret_cast<bool (*)(std::uintptr_t)>(MainBase() + TimedSwitchInput)(actor) ? 1 : 0;
    }

    bool HoldTimedSwitch(std::uintptr_t actor, std::uintptr_t ai, int onIdx) {
        if (!IsTimedSwitch(actor, ai) || onIdx < 0 || onIdx >= 2)
            return false;
        const auto child = Peek<std::uint16_t>(ai + 0x1c);
        if (child >= 2)
            return false;
        const float elapsed = 0.0f;
        std::memcpy(reinterpret_cast<void*>(ai + TimedSwitchElapsed), &elapsed, sizeof(elapsed));
        return child == onIdx || SetOnOffSwitch(ai, onIdx);
    }

    int GetSwitchTorchLit(std::uintptr_t actor, int* childIdx) {
        constexpr std::size_t Actor_RootAi = 0x558;
        constexpr int Slot_GetCurrentChild = 26;
        constexpr std::size_t Ai_ChildIdx = 0x1c, Ai_ChildCount = 0x28, Ai_Children = 0x30;
        constexpr std::uintptr_t SwitchTorchVtable = 0x1c95238, OffVtable = 0x1c1a5c8, OnVtable = 0x1c1a800;
        if (childIdx != nullptr)
            *childIdx = -1;
        if (s_Offsets == nullptr || actor == 0 || !CanReadMemory(actor + Actor_RootAi, 8))
            return -1;
        const auto& info = exl::util::GetMainModuleInfo();
        const auto inMain = [&](std::uintptr_t p) { return p >= info.m_Total.m_Start && p < info.m_Total.m_Start + info.m_Total.m_Size; };
        const auto inText = [&](std::uintptr_t p) { return p >= info.m_Text.m_Start && p < info.m_Text.m_Start + info.m_Text.m_Size; };
        /* Essai tc2 : l'enfant courant de mRootAi n'est pas l'IA SwitchTorch (-5 sur les 5 torches du sanctuaire 016) ;
           comme pour la bombe, il est l'IA « Root » du programme (BasicStatusRoot), dont l'enfant « 通常 » est l'IA
           SwitchTorch. On descend donc d'au plus 3 niveaux, chaque table virtuelle et fonction verifiees. */
        std::uintptr_t ai = Peek<std::uintptr_t>(actor + Actor_RootAi);
        if (!LooksLikeHeapPtr(ai))
            return -2;
        for (int depth = 0; depth < 3 && Peek<std::uintptr_t>(ai) != MainBase() + SwitchTorchVtable; depth++) {
            const auto vt = Peek<std::uintptr_t>(ai);
            if (!inMain(vt))
                return -3;
            const auto getChild = Peek<std::uintptr_t>(vt + Slot_GetCurrentChild * sizeof(std::uintptr_t));
            if (!inText(getChild))
                return -4;
            ai = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(getChild)(ai);
            if (!LooksLikeHeapPtr(ai))
                return -5; /* pas d'enfant courant (action sans enfant, ou etat sans IA) */
        }
        if (Peek<std::uintptr_t>(ai) != MainBase() + SwitchTorchVtable)
            return -5; /* autre etat de la racine (gelee, dans un coffre...) */
        if (!CanReadMemory(ai, 0x38))
            return -6;
        const auto count = Peek<std::uint32_t>(ai + Ai_ChildCount);
        const auto children = Peek<std::uintptr_t>(ai + Ai_Children);
        const auto idx = Peek<std::uint16_t>(ai + Ai_ChildIdx);
        if (count != 4 || !LooksLikeHeapPtr(children) || !CanReadMemory(children, 4 * sizeof(std::uintptr_t)))
            return -7;
        const auto off = Peek<std::uintptr_t>(children);
        const auto on = Peek<std::uintptr_t>(children + 2 * sizeof(std::uintptr_t));
        if (!LooksLikeHeapPtr(off) || !LooksLikeHeapPtr(on) || Peek<std::uintptr_t>(off) != MainBase() + OffVtable
            || Peek<std::uintptr_t>(on) != MainBase() + OnVtable)
            return -8;
        if (idx >= count)
            return -9; /* pas encore d'enfant */
        if (childIdx != nullptr)
            *childIdx = idx;
        return idx >= 2 ? 1 : 0;
    }

    /* Chemische vorm van een acteur, via de virtuele functie op vtable+0x308 (zoals SwitchTorch, main+0xa89090) ; 0 = geen. */
    std::uintptr_t GetActorChemical(std::uintptr_t actor) {
        constexpr std::size_t GetChemicalSlot = 0x308;
        if (s_Offsets == nullptr || actor == 0 || !IsWorldReady() || !CanReadMemory(actor, sizeof(std::uintptr_t)))
            return 0;
        const auto& module = exl::util::GetMainModuleInfo();
        const auto vtable = Peek<std::uintptr_t>(actor);
        const auto end = module.m_Total.m_Start + module.m_Total.m_Size;
        if (vtable < module.m_Total.m_Start || vtable > end - GetChemicalSlot - sizeof(std::uintptr_t))
            return 0;
        const auto getChemical = Peek<std::uintptr_t>(vtable + GetChemicalSlot);
        if (getChemical < module.m_Text.m_Start || getChemical >= module.m_Text.m_Start + module.m_Text.m_Size)
            return 0;
        const auto chemical = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(getChemical)(actor);
        return LooksLikeHeapPtr(chemical) && CanReadMemory(chemical, 0x20 + sizeof(std::uintptr_t)) ? chemical : 0;
    }

    /* chm::Object::setFire (1.9.0), argumenten zoals SwitchTorch (main+0xa89090) en de vuurwapens (main+0xb87468). */
    static void SetChemicalFire(std::uintptr_t chemical, unsigned blue) {
        constexpr std::uintptr_t Ignite = 0x10f1ab4;
        reinterpret_cast<void (*)(std::uintptr_t, unsigned, unsigned, unsigned, unsigned, unsigned)>(
            MainBase() + Ignite)(chemical, blue, 2, 0, 1, 0);
    }

    int GetActorFire(std::uintptr_t actor) {
        /* Toestand van de vorm op +0xc0 (gevraagde toestand +0xc1, main+0x10f0b80 neemt die over) : 2 = brandt. Ignite zet
           +0xc1 op 2, Extinguish werkt alleen bij 2, en SwitchTorch (main+0xa8918c) leest zo of de fakkel aan is.
           Uit de code van het spel gelezen, nog niet in het spel gemeten. */
        constexpr std::size_t Chemical_State = 0xc0, Chemical_Flags = 0xc;
        constexpr std::uint32_t Flag_Blue = 0x100000; /* setFire zet hem, SwitchTorch (main+0xa891a0) leest hem */
        const auto chemical = GetActorChemical(actor);
        if (chemical == 0 || !CanReadMemory(chemical + Chemical_State, 1))
            return -1;
        if (Peek<std::uint8_t>(chemical + Chemical_State) != 2)
            return 0;
        return (Peek<std::uint32_t>(chemical + Chemical_Flags) & Flag_Blue) != 0 ? 2 : 1;
    }

    int GetActorBurning(std::uintptr_t actor) {
        const int fire = GetActorFire(actor);
        return fire > 0 ? 1 : fire;
    }

    int IgniteWood(std::uintptr_t actor, bool blue) {
        /* Materiaal +0x1f0 : bit 0 kan branden, bit 3 metaal (de Vlammenzwaarden gaan met hun eigen lading aan, niet zo).
           Vorm : +0xbe bit 0 onbrandbaar gemaakt, +0xc0 en +0xc1 toestand nu en gevraagd, 0 = gewoon. */
        constexpr std::size_t Chemical_NoBurn = 0xbe, Chemical_State = 0xc0, Material_Attribute = 0x1f0;
        const auto chemical = GetActorChemical(actor);
        if (chemical == 0 || !CanReadMemory(chemical + Chemical_State, 2))
            return -1;
        const auto material = Peek<std::uintptr_t>(chemical + 0x20);
        if (!LooksLikeHeapPtr(material) || !CanReadMemory(material + Material_Attribute, sizeof(std::uint32_t)))
            return -1;
        if ((Peek<std::uint32_t>(material + Material_Attribute) & 9u) != 1u || (Peek<std::uint8_t>(chemical + Chemical_NoBurn) & 1u) != 0
            || (Peek<std::uint16_t>(chemical + Chemical_State) != 0 && !(blue && GetActorFire(actor) == 1)))
            return 0;
        SetChemicalFire(chemical, blue ? 1 : 0);
        return 1;
    }

    int IsPlayerOnRaft(std::uintptr_t player) {
        constexpr std::size_t Player_RaftFlags = 0xc99;
        if (s_Offsets == nullptr || player == 0 || !CanReadMemory(player + Player_RaftFlags, 1))
            return -1;
        return (Peek<std::uint8_t>(player + Player_RaftFlags) >> 1) & 1;
    }

    bool SetSwitchTorchFire(std::uintptr_t actor, bool lit) {
        /* BOTW 1.9.0 : l'allumage reprend les arguments de SwitchTorch (main+0xa89090), dont la couleur tiree du
           materiau. L'extinction reprend l'appel de SwitchTorch et d'EventFireControl (main+0x6499c0). */
        constexpr std::uintptr_t Extinguish = 0x10f1f44;
        const auto chemical = GetActorChemical(actor);
        if (chemical == 0)
            return false;
        if (!lit) {
            reinterpret_cast<void (*)(std::uintptr_t)>(MainBase() + Extinguish)(chemical);
            return true;
        }
        const auto material = Peek<std::uintptr_t>(chemical + 0x20);
        if (material == 0 || !CanReadMemory(material + 0x1f0, sizeof(std::uint32_t)))
            return false;
        SetChemicalFire(chemical, (Peek<std::uint32_t>(material + 0x1f0) >> 21) & 1u);
        return true;
    }

    /* Extinguish (main+0x10f1f44) zet alleen de gevraagde toestand +0xc1 op 0. De toestand nu (+0xc0) volgt pas als het spel
       de vorm weer doorrekent (main+0x10f0a48), en in diezelfde stap mag alles in de buurt hem weer aansteken. Het spel
       maakt een gedoofd wapen (main+0xb87afc) en een gedoofde brandstof (main+0xba6e9c) daarom meteen onbrandbaar :
       main+0x10f1ffc, +0xbe bit 0, de bit waarop setFire weigert. Doorrekenen doet setFire zelf ook, met dezelfde argumenten. */
    static void SetChemicalNoBurn(std::uintptr_t chemical, bool noBurn) {
        constexpr std::uintptr_t SetNoBurn = 0x10f1ffc;
        reinterpret_cast<void (*)(std::uintptr_t, bool)>(MainBase() + SetNoBurn)(chemical, noBurn);
    }

    bool DampWood(std::uintptr_t actor) {
        constexpr std::uintptr_t Extinguish = 0x10f1f44, Calc = 0x10f0a48;
        const auto chemical = GetActorChemical(actor);
        if (chemical == 0)
            return false;
        reinterpret_cast<void (*)(std::uintptr_t)>(MainBase() + Extinguish)(chemical);
        SetChemicalNoBurn(chemical, true);
        reinterpret_cast<void (*)(std::uintptr_t, bool)>(MainBase() + Calc)(chemical, false);
        return true;
    }

    bool AllowBurn(std::uintptr_t actor) {
        const auto chemical = GetActorChemical(actor);
        if (chemical == 0)
            return false;
        SetChemicalNoBurn(chemical, false);
        return true;
    }

    int GetBombArrowLook(std::uintptr_t actor) {
        constexpr std::size_t Chemical_State = 0xc0, Chemical_Water = 0xd0, Chemical_WaterKind = 0xd4, Chemical_Rain = 0x18c,
                              Chemical_Wet = 0x190;
        const auto chemical = GetActorChemical(actor);
        if (chemical == 0 || !CanReadMemory(chemical + Chemical_State, Chemical_Wet + sizeof(float) - Chemical_State))
            return coop::arrow_rules::BombUnread;
        return coop::arrow_rules::LookBomb({ Peek<std::uint8_t>(chemical + Chemical_State), Peek<std::uint8_t>(chemical + Chemical_State + 1),
            Peek<float>(chemical + Chemical_Rain), Peek<float>(chemical + Chemical_Wet), Peek<float>(chemical + Chemical_Water),
            Peek<std::uint8_t>(chemical + Chemical_WaterKind) });
    }

    int GetFireDetail(std::uintptr_t actor) {
        constexpr std::size_t Chemical_NoBurn = 0xbe, Chemical_State = 0xc0;
        const auto chemical = GetActorChemical(actor);
        if (chemical == 0 || !CanReadMemory(chemical + Chemical_NoBurn, 4))
            return -1;
        return Peek<std::uint8_t>(chemical + Chemical_State) * 100 + Peek<std::uint8_t>(chemical + Chemical_State + 1) * 10
            + (Peek<std::uint8_t>(chemical + Chemical_NoBurn) & 1);
    }

    /*
     * SwitchStepSliderConstraint (main 1.9.0) : fabrique 0xb5d478, constructeur 0x7672cc,
     * vtable 0x1c31470. La transition du jeu a 0x767b38 efface l'octet +0xe0 au relachement
     * et le pose a 1 quand l'interrupteur s'active. Le bouton peut deja etre enfonce au premier releve.
     */
    int GetSwitchStepPressed(std::uintptr_t actor) {
        constexpr std::size_t Actor_RootAi = 0x558;
        constexpr std::size_t Ai_Pressed = 0xe0;
        constexpr int Slot_GetCurrentChild = 26;
        constexpr std::uintptr_t SwitchStepVtable = 0x1c31470;
        if (s_Offsets == nullptr || actor == 0 || !CanReadMemory(actor + Actor_RootAi, sizeof(std::uintptr_t)))
            return -1;

        const auto& module = exl::util::GetMainModuleInfo();
        const auto stepVtable = MainBase() + SwitchStepVtable;
        auto ai = Peek<std::uintptr_t>(actor + Actor_RootAi);
        for (int depth = 0; depth < 4; depth++) {
            if (!LooksLikeHeapPtr(ai) || !CanReadMemory(ai, sizeof(std::uintptr_t)))
                return -1;
            const auto vtable = Peek<std::uintptr_t>(ai);
            if (vtable == stepVtable) {
                if (!CanReadMemory(ai, Ai_Pressed + 1) || Peek<std::uintptr_t>(ai + 8) != actor)
                    return -1;
                return Peek<std::uint8_t>(ai + Ai_Pressed) != 0;
            }

            const auto slot = vtable + Slot_GetCurrentChild * sizeof(std::uintptr_t);
            if (vtable < module.m_Total.m_Start || slot >= module.m_Total.m_Start + module.m_Total.m_Size)
                return -1;
            const auto getChild = Peek<std::uintptr_t>(slot);
            if (getChild < module.m_Text.m_Start || getChild >= module.m_Text.m_Start + module.m_Text.m_Size)
                return -1;
            ai = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(getChild)(ai);
        }
        return -1;
    }

    /*
     * NOTES 6.31 (analyse Codex relue, adresses verifiees ici) :
     * - action « DungeonRotateGyro » : fabrique main+0x1caf520 -> main+0xb5e588 -> constructeur main+0x634144, table
     *   virtuelle main+0x1be50a8. Enfant « 回転 » de l'IA racine DungeonRotateTag, choisi seulement quand le terminal est
     *   tenu (main+0x837cf4) ; sinon « 待機 ».
     * - +0x74 : rotation courante du plateau, Matrix33f par lignes ; +0x50/+0x5c/+0x68 : ses trois colonnes gardees
     *   (calc_ reconstruit +0x74 depuis elles, main+0x6344f4..0x634504).
     * - application (calc_, main+0x634508..0x634660) : E = [R | p - R.p], p = translation de la matrice de l'acteur
     *   (acteur+0x3dc/+0x3ec/+0x3fc), puis main+0x130bd60(mgr, &groupe, &E, priorite) avec mgr = (*(*(main+0x1d66ab0)))
     *   +0x158 (main+0x6345ac..0x6345b8, saute si nul), groupe = *(acteur+0x5a8) et priorite = *(int*)*(action+0x30)
     *   (enter_, main+0x6342a4..0x6342b4). main+0x130bd60 cherche le groupe dans la liste du gestionnaire, sous verrou
     *   (main+0x130bbf0), avant main+0x130d19c (StaticCompoundRigidBodyGroup::setExtraTransform).
     */
    namespace {
        constexpr std::uintptr_t GyroVtable = 0x1be50a8;
        constexpr std::size_t Gyro_Rot = 0x74, Gyro_Params = 0x30;
    }

    std::uintptr_t FindGyroAction(std::uintptr_t actor, bool* active) {
        constexpr std::size_t Actor_RootAi = 0x558;
        constexpr int Slot_GetCurrentChild = 26;
        constexpr std::size_t Ai_ChildIdx = 0x1c, Ai_ChildCount = 0x28, Ai_Children = 0x30;
        *active = false;
        if (s_Offsets == nullptr || actor == 0 || !CanReadMemory(actor + Actor_RootAi, 8))
            return 0;
        const auto& info = exl::util::GetMainModuleInfo();
        const auto inMain = [&](std::uintptr_t p) { return p >= info.m_Total.m_Start && p < info.m_Total.m_Start + info.m_Total.m_Size; };
        const auto inText = [&](std::uintptr_t p) { return p >= info.m_Text.m_Start && p < info.m_Text.m_Start + info.m_Text.m_Size; };
        std::uintptr_t ai = Peek<std::uintptr_t>(actor + Actor_RootAi);
        for (int depth = 0; depth < 3; depth++) {
            if (!LooksLikeHeapPtr(ai) || !CanReadMemory(ai, 0x38))
                return 0;
            const auto vt = Peek<std::uintptr_t>(ai);
            if (!inMain(vt))
                return 0;
            /* Enfants de cette IA : l'action gyroscopique est-elle parmi eux ? */
            const auto count = Peek<std::uint32_t>(ai + Ai_ChildCount);
            const auto children = Peek<std::uintptr_t>(ai + Ai_Children);
            if (count > 0 && count <= 16 && LooksLikeHeapPtr(children) && CanReadMemory(children, count * sizeof(std::uintptr_t))) {
                for (std::uint32_t i = 0; i < count; i++) {
                    const auto c = Peek<std::uintptr_t>(children + i * sizeof(std::uintptr_t));
                    if (LooksLikeHeapPtr(c) && CanReadMemory(c, 0x130) && Peek<std::uintptr_t>(c) == MainBase() + GyroVtable) {
                        *active = Peek<std::uint16_t>(ai + Ai_ChildIdx) == i;
                        return c;
                    }
                }
            }
            const auto getChild = Peek<std::uintptr_t>(vt + Slot_GetCurrentChild * sizeof(std::uintptr_t));
            if (!inText(getChild))
                return 0;
            ai = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(getChild)(ai);
        }
        return 0;
    }

    bool GetGyroRotation(std::uintptr_t action, float out[9]) {
        if (action == 0 || !CanReadMemory(action + Gyro_Rot, 9 * sizeof(float)))
            return false;
        for (int i = 0; i < 9; i++)
            out[i] = Peek<float>(action + Gyro_Rot + i * sizeof(float));
        return true;
    }

    bool ApplyGyroRotation(std::uintptr_t actor, std::uintptr_t action, const float rot[9]) {
        constexpr std::uintptr_t MgrGot = 0x1d66ab0, SetExtraTransform = 0x130bd60;
        constexpr std::size_t Mgr_Offset = 0x158, Actor_Group = 0x5a8;
        if (s_Offsets == nullptr || actor == 0 || action == 0 || Peek<std::uintptr_t>(action) != MainBase() + GyroVtable)
            return false;
        if (!CanReadMemory(actor + 0x3d0, 0x30) || !CanReadMemory(actor + Actor_Group, 8) || !CanReadMemory(action, 0x130))
            return false;
        const auto params = Peek<std::uintptr_t>(action + Gyro_Params);
        if (params == 0 || !CanReadMemory(params, 4))
            return false;
        const auto got = Peek<std::uintptr_t>(MainBase() + MgrGot);
        if (got == 0 || !CanReadMemory(got, 8))
            return false;
        const auto inst = Peek<std::uintptr_t>(got);
        if (!LooksLikeHeapPtr(inst) || !CanReadMemory(inst + Mgr_Offset, 8))
            return false;
        const auto mgr = Peek<std::uintptr_t>(inst + Mgr_Offset);
        if (!LooksLikeHeapPtr(mgr))
            return false;
        std::uintptr_t group = Peek<std::uintptr_t>(actor + Actor_Group);
        if (group == 0)
            return false;
        const int priority = Peek<int>(params);
        const float p[3] = { Peek<float>(actor + 0x3dc), Peek<float>(actor + 0x3ec), Peek<float>(actor + 0x3fc) };
        alignas(16) float e[12];
        for (int r = 0; r < 3; r++) {
            const float* row = rot + r * 3;
            e[r * 4 + 0] = row[0];
            e[r * 4 + 1] = row[1];
            e[r * 4 + 2] = row[2];
            e[r * 4 + 3] = p[r] - (row[0] * p[0] + row[1] * p[1] + row[2] * p[2]);
        }
        /* Rangee aussi dans l'action (+0x74) : si ce joueur prend ensuite le terminal, il repart d'ici. Les colonnes gardees
           (+0x50/+0x5c/+0x68) ne sont pas touchees : leur ordre n'est pas prouve. */
        auto* a = reinterpret_cast<volatile float*>(action + Gyro_Rot);
        for (int i = 0; i < 9; i++)
            a[i] = rot[i];
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t*, const float*, int)>(MainBase() + SetExtraTransform)(mgr, &group, e,
            priority);
        return true;
    }

    int ExplodeRemoteBomb(std::uintptr_t actor) {
        constexpr std::size_t Actor_RootAi = 0x558;
        constexpr int Slot_GetCurrentChild = 26;
        constexpr std::uintptr_t RemoteBombAiVtable = 0x1c875f0, ChangeToExplodeChild = 0xa20ab4;
        if (s_Offsets == nullptr || actor == 0)
            return -1;
        const auto& info = exl::util::GetMainModuleInfo();
        const auto inMain = [&](std::uintptr_t p) { return p >= info.m_Total.m_Start && p < info.m_Total.m_Start + info.m_Total.m_Size; };
        const auto inText = [&](std::uintptr_t p) { return p >= info.m_Text.m_Start && p < info.m_Text.m_Start + info.m_Text.m_Size; };
        const auto root = Peek<std::uintptr_t>(actor + Actor_RootAi);
        if (!LooksLikeHeapPtr(root))
            return -2;
        const auto rootVt = Peek<std::uintptr_t>(root);
        if (!inMain(rootVt))
            return -3;
        const auto getChild = Peek<std::uintptr_t>(rootVt + Slot_GetCurrentChild * sizeof(std::uintptr_t));
        if (!inText(getChild))
            return -4;
        const auto ai = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(getChild)(root);
        if (!LooksLikeHeapPtr(ai))
            return -5;
        if (Peek<std::uintptr_t>(ai) != MainBase() + RemoteBombAiVtable)
            return -6; /* pas l'IA RemoteBomb (autre etat de l'IA racine) : on ne touche a rien */
        /* NOTES 6.14 : RemoteBomb::changeToExplosionReserved (main+0xa20748) essayee a la place (bt8) : la copie
           n'explose pas du tout (reste jusqu'au retrait de secours). On garde l'explosion directe. */
        reinterpret_cast<void (*)(std::uintptr_t)>(MainBase() + ChangeToExplodeChild)(ai);
        return 0;
    }

    namespace {
        bool Near(float a, float b) { const float d = a - b; return d > -0.05f && d < 0.05f; }

        /* Cherche la position `pos` dans [base, base+size) : triplet contigu ou colonne de Matrix34f. */
        void ScanForPos(const char* label, std::uintptr_t base, std::size_t size, const float pos[3]) {
            for (std::size_t off = 0; off + 0x30 <= size; off += 4) {
                const float a = Peek<float>(base + off);
                if (!Near(a, pos[0]))
                    continue;
                if (Near(Peek<float>(base + off + 4), pos[1]) && Near(Peek<float>(base + off + 8), pos[2]))
                    Logging.Log("[botw-coop] positieplek : %s +0x%lx (vector)", label, off);
                if (Near(Peek<float>(base + off + 0x10), pos[1]) && Near(Peek<float>(base + off + 0x20), pos[2]))
                    Logging.Log("[botw-coop] positieplek : %s +0x%lx (matrixkolom, matrix op +0x%lx)", label, off, off - 0xc);
            }
        }
    }

    void LogPositionSites(std::uintptr_t actor) {
        float pos[3];
        GetActorPos(actor, pos);
        Logging.Log("[botw-coop] positieplekken : acteur=%lx pos=(%.2f, %.2f, %.2f) mMainBody=%lx mTgtBody=%lx mPhysicsMtx=%lx mPhysics=%lx",
            actor, static_cast<double>(pos[0]), static_cast<double>(pos[1]), static_cast<double>(pos[2]),
            Peek<std::uintptr_t>(actor + 0x190), Peek<std::uintptr_t>(actor + 0x198),
            Peek<std::uintptr_t>(actor + 0x3c8), Peek<std::uintptr_t>(actor + 0x578));
        ScanForPos("acteur", actor, 0xa00, pos);
        char label[48];
        for (std::size_t off = 0x68; off < 0xa00; off += 8) {
            const auto p = Peek<std::uintptr_t>(actor + off);
            if (!LooksLikeHeapPtr(p) || (p >= actor && p < actor + 0xa00))
                continue;
            /* On reste dans la zone du tas ou vit l'acteur (meme giga-octet), pour ne lire que de la memoire mappee. */
            if ((p >> 32) != (actor >> 32))
                continue;
            std::snprintf(label, sizeof(label), "*(acteur+0x%lx)", off);
            ScanForPos(label, p, 0x300, pos);
            if (off == 0x578) {
                for (std::size_t o2 = 0; o2 < 0x198; o2 += 8) {
                    const auto q = Peek<std::uintptr_t>(p + o2);
                    if (!LooksLikeHeapPtr(q) || (q >> 32) != (actor >> 32))
                        continue;
                    std::snprintf(label, sizeof(label), "*(*(acteur+0x578)+0x%lx)", o2);
                    ScanForPos(label, q, 0x400, pos);
                }
            }
        }
        Logging.Log("[botw-coop] positieplekken : einde");
    }

    /*
     * Deplacement d'un acteur a controleur de personnage (PNJ : pas de mMainBody).
     * Actor::mPhysics (+0x578, InstanceSet) -> mCharacterController (+0x80 d'apres
     * physInstanceSet.h ; +0xf8 est mNavMeshCharacter, dont la position n'est qu'une
     * copie : y ecrire n'a aucun effet, essai ex1). On cherche dans le controleur
     * les pointeurs vers des ksys::phys::RigidBody et on les place par setTransform.
     */
    namespace {
        /* p est-il un ksys::phys::RigidBody ? (MotionAccessor a +0xb8 dont mBody revient sur p, vtable dans main) */
        /* La plage [addr, addr+size) est-elle mappee et lisible ? (svcQueryMemory) */
        /* Via de onthouden gebieden (CanRead) : een systeemaanroep per lichaam en per beeld liep op met veel acteurs. */
        bool IsReadable(std::uintptr_t addr, std::size_t size) {
            return CanRead(addr, size);
        }

        std::uintptr_t BodyAccessor(std::uintptr_t p, bool probe) {
            if (!LooksLikeHeapPtr(p) || (probe && !IsReadable(p, 0xc0)))
                return 0;
            const auto accessor = Peek<std::uintptr_t>(p + 0xb8);
            if (!LooksLikeHeapPtr(accessor) || !(probe ? IsReadable(accessor, 0x10) : CanRead(accessor, 0x10)) || Peek<std::uintptr_t>(accessor + 0x8) != p)
                return 0;
            const auto vtable = Peek<std::uintptr_t>(accessor);
            const auto& info = exl::util::GetMainModuleInfo();
            if (vtable < info.m_Total.m_Start || vtable >= info.m_Total.m_Start + info.m_Total.m_Size)
                return 0;
            const auto fn = Peek<std::uintptr_t>(vtable + 2 * sizeof(std::uintptr_t));
            if (fn < info.m_Text.m_Start || fn >= info.m_Text.m_Start + info.m_Text.m_Size)
                return 0;
            return accessor;
        }
    }

    /*
     * NOTES 6.27 : corps physiques d'un acteur autres que le principal. Actor::mPhysics (+0x578, InstanceSet) a sa
     * liste de RigidBodySet en +0x40 (nombre) / +0x48 (tableau) : meme lecture que ExplodeReserved::leave_ (main+0x655674)
     * en 1.9.0 (sead::PtrArray, physInstanceSet.h : mRigidBodySets). Dans chaque RigidBodySet, la liste de ses corps
     * (sead::PtrArray<RigidBody> mRigidBodies, physRigidBodySet.h) est cherchee dans les 0x80 premiers octets : un
     * {nombre 1..32, capacite >= nombre, tableau} dont chaque element est un ksys::phys::RigidBody (BodyAccessor).
     * Renvoie le premier corps dynamique (getMotionType == 0) different de Actor::mMainBody, 0 sinon.
     */
    std::uintptr_t FindActorDynamicBody(std::uintptr_t actor) {
        constexpr std::uintptr_t GetMotionType = 0x12d2830;
        if (actor == 0 || !CanReadMemory(actor + 0x578, 8))
            return 0;
        const auto physics = Peek<std::uintptr_t>(actor + 0x578);
        const auto mainBody = Peek<std::uintptr_t>(actor + 0x190);
        if (!LooksLikeHeapPtr(physics) || !IsReadable(physics, 0x50))
            return 0;
        const int sets = Peek<std::int32_t>(physics + 0x40);
        const auto setArray = Peek<std::uintptr_t>(physics + 0x48);
        if (sets <= 0 || sets > 16 || !LooksLikeHeapPtr(setArray) || !IsReadable(setArray, 8ull * sets))
            return 0;
        for (int i = 0; i < sets; i++) {
            const auto set = Peek<std::uintptr_t>(setArray + 8ull * i);
            if (!LooksLikeHeapPtr(set) || !IsReadable(set, 0x90))
                continue;
            for (std::size_t off = 0; off + 0x10 <= 0x80; off += 8) {
                const int n = Peek<std::int32_t>(set + off), cap = Peek<std::int32_t>(set + off + 4);
                const auto arr = Peek<std::uintptr_t>(set + off + 8);
                if (n <= 0 || n > 32 || cap < n || cap > 256 || !LooksLikeHeapPtr(arr) || !IsReadable(arr, 8ull * n))
                    continue;
                bool all = true;
                for (int k = 0; k < n && all; k++)
                    all = BodyAccessor(Peek<std::uintptr_t>(arr + 8ull * k), true) != 0;
                if (!all)
                    continue;
                for (int k = 0; k < n; k++) {
                    const auto body = Peek<std::uintptr_t>(arr + 8ull * k);
                    if (body != mainBody && IsReadable(body, 0x70)
                        && reinterpret_cast<int (*)(std::uintptr_t)>(MainBase() + GetMotionType)(body) == 0)
                        return body;
                }
                break; /* liste trouvee pour ce RigidBodySet */
            }
        }
        return 0;
    }

    /*
     * Nom Havok d'un corps : RigidBody::mHkBody (+0x78 : IDisposer 0x20, vtable RigidBase, sead::CriticalSection 0x40,
     * mFlags, mMotionFlags, mContactMask ; coherent avec mMotionAccessor a +0xb8 deja utilise) -> hkpWorldObject::m_name
     * (hkStringPtr : pointeur dont le bit 0 marque la possession). L'offset de m_name dans hkpWorldObject depend de la
     * taille de hkpLinkedCollidable : il est cherche une fois, sur un nom qui commence par « WeakPoint » (corps de la
     * Bete du Fleau, Physics/GanonBeast.bphysics), puis garde. Avant cela, chaque corps est cherche (outil de dev).
     */
    namespace {
        std::uintptr_t s_HkNameOffset = 0;

        bool IsBodyNameAt(std::uintptr_t p) {
            if (p < 0x10000 || (p & 0xffff000000000000ull) != 0)
                return false;
            /* Une seule requete memoire : 64 octets lisibles, sinon 16 (fin de region). */
            const int limit = IsReadable(p, 64) ? 63 : (IsReadable(p, 16) ? 15 : 0);
            if (limit == 0)
                return false;
            const auto* s = reinterpret_cast<const char*>(p);
            int n = 0;
            for (; n < limit; n++) {
                const char c = s[n];
                if (c == '\0')
                    break;
                if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
                    return false;
            }
            return n >= 3 && n < limit;
        }

        const char* BodyHavokName(std::uintptr_t body) {
            const auto hk = Peek<std::uintptr_t>(body + 0x78);
            if (!LooksLikeHeapPtr(hk) || !IsReadable(hk, 0x180))
                return nullptr;
            if (s_HkNameOffset != 0) {
                const auto p = Peek<std::uintptr_t>(hk + s_HkNameOffset) & ~std::uintptr_t { 1 };
                return IsBodyNameAt(p) ? reinterpret_cast<const char*>(p) : nullptr;
            }
            for (std::uintptr_t off = 0x20; off < 0x180; off += 8) {
                const auto p = Peek<std::uintptr_t>(hk + off) & ~std::uintptr_t { 1 };
                if (!IsBodyNameAt(p))
                    continue;
                const auto* name = reinterpret_cast<const char*>(p);
                if (std::strncmp(name, "WeakPoint", 9) == 0) {
                    s_HkNameOffset = off;
                    Logging.Log("[botw-coop] fysica : Havok-naam van de lichamen op hkpRigidBody+0x%lx (\"%s\")",
                        static_cast<unsigned long>(off), name);
                }
                return name;
            }
            return nullptr;
        }
    }

    int ForEachActorBody(std::uintptr_t actor, bool (*fn)(std::uintptr_t body, const char* name, void* user), void* user) {
        if (actor == 0 || fn == nullptr || !CanReadMemory(actor + 0x578, 8))
            return 0;
        const auto physics = Peek<std::uintptr_t>(actor + 0x578);
        if (!LooksLikeHeapPtr(physics) || !IsReadable(physics, 0x50))
            return 0;
        const int sets = Peek<std::int32_t>(physics + 0x40);
        const auto setArray = Peek<std::uintptr_t>(physics + 0x48);
        if (sets <= 0 || sets > 16 || !LooksLikeHeapPtr(setArray) || !IsReadable(setArray, 8ull * sets))
            return 0;
        int seen = 0;
        for (int i = 0; i < sets; i++) {
            const auto set = Peek<std::uintptr_t>(setArray + 8ull * i);
            if (!LooksLikeHeapPtr(set) || !IsReadable(set, 0x90))
                continue;
            /* RigidBodySet::mRigidBodies (sead::PtrArray) : cherche comme dans FindActorDynamicBody, jusqu'a 128 corps. */
            for (std::size_t off = 0; off + 0x10 <= 0x80; off += 8) {
                const int n = Peek<std::int32_t>(set + off), cap = Peek<std::int32_t>(set + off + 4);
                const auto arr = Peek<std::uintptr_t>(set + off + 8);
                if (n <= 0 || n > 128 || cap < n || cap > 512 || !LooksLikeHeapPtr(arr) || !IsReadable(arr, 8ull * n))
                    continue;
                bool all = true;
                for (int k = 0; k < n && all; k++)
                    all = BodyAccessor(Peek<std::uintptr_t>(arr + 8ull * k), true) != 0;
                if (!all)
                    continue;
                for (int k = 0; k < n; k++) {
                    const auto body = Peek<std::uintptr_t>(arr + 8ull * k);
                    const char* name = BodyHavokName(body);
                    seen++;
                    if (fn(body, name != nullptr ? name : "", user))
                        return seen;
                }
                break;
            }
        }
        return seen;
    }

    std::int64_t GetBodyFlags(std::uintptr_t body) {
        if (BodyAccessor(body, true) == 0)
            return -1;
        return Peek<std::uint32_t>(body + 0x68);
    }

    /* Matrice monde d'un corps (MotionAccessor::getTransform, 7e virtuelle apres les 2 de SEAD_RTTI_BASE :
       physMotionAccessor.h). false si le corps n'est pas valide. */
    bool GetBodyTransform(std::uintptr_t body, float out[12]) {
        const auto accessor = BodyAccessor(body, true);
        if (accessor == 0)
            return false;
        const auto vtable = Peek<std::uintptr_t>(accessor);
        const auto fn = Peek<std::uintptr_t>(vtable + 6 * sizeof(std::uintptr_t));
        const auto& info = exl::util::GetMainModuleInfo();
        if (fn < info.m_Text.m_Start || fn >= info.m_Text.m_Start + info.m_Text.m_Size)
            return false;
        reinterpret_cast<void (*)(std::uintptr_t, float*)>(fn)(accessor, out);
        return true;
    }

    /* Position monde d'un corps (MotionAccessor, 5e virtuelle : c'est le chemin de RigidBody::getPosition,
       main+0x12d3e88 en 1.9.0, qu'appelle getGanonBeastWeakPointPos, main+0xbb17e0). false si le corps n'est pas valide. */
    bool GetBodyPosition(std::uintptr_t body, float out[3]) {
        const auto accessor = BodyAccessor(body, true);
        if (accessor == 0)
            return false;
        const auto vtable = Peek<std::uintptr_t>(accessor);
        const auto fn = Peek<std::uintptr_t>(vtable + 4 * sizeof(std::uintptr_t));
        const auto& info = exl::util::GetMainModuleInfo();
        if (fn < info.m_Text.m_Start || fn >= info.m_Text.m_Start + info.m_Text.m_Size)
            return false;
        /* Tampon de 16 octets aligne : sead::Vector3f attendu, mais un hkVector4 (4 flottants) ne deborderait pas. */
        alignas(16) float tmp[4] = {};
        reinterpret_cast<void (*)(std::uintptr_t, float*)>(fn)(accessor, tmp);
        out[0] = tmp[0];
        out[1] = tmp[1];
        out[2] = tmp[2];
        return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
    }

    /* Place un corps (MotionAccessor::setTransform, comme SetActorBodyTransform). false si le corps n'est pas valide. */
    bool SetBodyTransform(std::uintptr_t body, const float mtx[12]) {
        const auto accessor = BodyAccessor(body, true);
        if (accessor == 0)
            return false;
        const auto fn = Peek<std::uintptr_t>(Peek<std::uintptr_t>(accessor) + 2 * sizeof(std::uintptr_t));
        reinterpret_cast<void (*)(std::uintptr_t, const float*, bool)>(fn)(accessor, mtx, true);
        return true;
    }

    int SetEnemyCharacterTransform(std::uintptr_t actor, const float mtx[12]) {
        /* BOTW 1.9.0. Actor::setMtx choisit le corps actif du controleur
           (main+0x12a8e64), actualise mMtx et previent le modele. */
        constexpr std::uintptr_t ActorSetMtx = 0x15337ac;
        if (s_Offsets == nullptr || !CanRead(actor, 0x580))
            return -1;
        const auto physics = Peek<std::uintptr_t>(actor + 0x578);
        if (!LooksLikeHeapPtr(physics) || !CanRead(physics, 0x98))
            return -1;

        /* InstanceSet::mRagdollInstance et RagdollInstance::getWorldState
           (main+0x157d7c4) dans l'image 1.9.0. */
        const auto ragdoll = Peek<std::uintptr_t>(physics + 0x90);
        if (ragdoll != 0) {
            if (!LooksLikeHeapPtr(ragdoll) || !CanRead(ragdoll, 0xc4))
                return -3;
            if ((Peek<std::uint32_t>(ragdoll + 0xc0) & 0x10u) != 0)
                return 0;
        }

        const auto cc = Peek<std::uintptr_t>(physics + 0x80);
        if (cc == 0)
            return -2;
        if (!LooksLikeHeapPtr(cc) || !CanRead(cc, 0x2a8))
            return -3;
        const bool alternateBody = (Peek<std::uint8_t>(cc + 0x122) & 1u) != 0;
        const auto body = Peek<std::uintptr_t>(cc + (alternateBody ? 0x2a0 : 0x8));
        if (!LooksLikeHeapPtr(body) || !CanRead(body, 0xc0))
            return -3;
        const auto accessor = Peek<std::uintptr_t>(body + 0xb8);
        if (!CanRead(accessor, 0x10) || BodyAccessor(body, false) == 0)
            return -3;

        using SetMtxFn = void (*)(std::uintptr_t, const float*, bool, bool);
        reinterpret_cast<SetMtxFn>(MainBase() + ActorSetMtx)(actor, mtx, true, false);
        return 2;
    }

    int SetActorCharacterPos(std::uintptr_t actor, const float mtx[12], bool log) {
        const auto physics = Peek<std::uintptr_t>(actor + 0x578);
        if (!LooksLikeHeapPtr(physics))
            return -1;
        if (!CanRead(physics, 0x88))
            return -1;
        const auto cc = Peek<std::uintptr_t>(physics + 0x80);
        if (!LooksLikeHeapPtr(cc))
            return -2;
        /* Recherche des corps une seule fois par controleur (lectures sondees), puis reutilisation. */
        /* Plusieurs acteurs sont deplaces a tour de role (personnage distant, ennemis suivis) :
           petit cache de controleurs, recycle a tour de role. */
        struct CcCache {
            std::uintptr_t m_Cc = 0;
            std::uintptr_t m_Bodies[8] = {};
            std::uint16_t m_Offsets[8] = {};
            int m_NumBodies = 0;
        };
        static CcCache s_Cache[16];
        static int s_CacheNext = 0;
        static int s_Scans = 0;
        CcCache* entry = nullptr;
        for (auto& c : s_Cache)
            if (c.m_Cc == cc)
                entry = &c;
        /* Na een laadscherm kan op dit adres een andere controller staan : zijn lichamen horen er nog in te staan. */
        if (entry != nullptr) {
            bool same = CanRead(cc, 0x400);
            for (int i = 0; same && i < entry->m_NumBodies; i++)
                same = Peek<std::uintptr_t>(cc + entry->m_Offsets[i]) == entry->m_Bodies[i];
            if (!same)
                *entry = {};
        }
        if (entry == nullptr || entry->m_Cc == 0) {
            if (!IsReadable(cc, 0x400))
                return -3;
            if (entry == nullptr) {
                entry = &s_Cache[s_CacheNext];
                s_CacheNext = (s_CacheNext + 1) % 16;
            }
            *entry = {};
            entry->m_Cc = cc;
            s_Scans++;
            const bool verbose = s_Scans <= 6;
            if (verbose) {
                float apos[3];
                GetActorPos(actor, apos);
                ScanForPos("controleur", cc, 0x400, apos);
            }
            for (std::size_t off = 0; off < 0x400 && entry->m_NumBodies < 8; off += 8) {
                const auto p = Peek<std::uintptr_t>(cc + off);
                if (BodyAccessor(p, true) == 0)
                    continue;
                bool dup = false;
                for (int i = 0; i < entry->m_NumBodies; i++)
                    dup = dup || entry->m_Bodies[i] == p;
                if (dup)
                    continue;
                entry->m_Offsets[entry->m_NumBodies] = static_cast<std::uint16_t>(off);
                entry->m_Bodies[entry->m_NumBodies++] = p;
                if (verbose)
                    Logging.Log("[botw-coop] personagecontroller %lx : lichaam %lx op +0x%lx", cc, p, off);
            }
            if (verbose || s_Scans % 50 == 0)
                Logging.Log("[botw-coop] personagecontroller %lx : %d lichamen (zoektocht nr.%d)", cc, entry->m_NumBodies, s_Scans);
        }
        (void)log;
        std::uintptr_t* const s_Bodies = entry->m_Bodies;
        const int s_NumBodies = entry->m_NumBodies;
        int moved = 0;
        for (int i = 0; i < s_NumBodies; i++) {
            if (!CanRead(s_Bodies[i], 0xc0))
                continue;
            const auto accessor = BodyAccessor(s_Bodies[i], false);
            if (accessor == 0 || !CanRead(accessor, 0x10))
                continue;
            using SetTransformFn = void (*)(std::uintptr_t self, const float* mtx, bool propagate);
            const auto fn = Peek<std::uintptr_t>(Peek<std::uintptr_t>(accessor) + 2 * sizeof(std::uintptr_t));
            reinterpret_cast<SetTransformFn>(fn)(accessor, mtx, true);
            moved++;
        }
        return moved;
    }
    namespace {
        /* Outil de test (essai chute) : acteur maintenu en l'air quelques images. */
        std::uintptr_t s_DropActor = 0;
        float s_DropMtx[12];
        int s_DropFrames = 0;
    }

    void DropHoldOnFrame() {
        if (s_DropFrames <= 0)
            return;
        s_DropFrames--;
        if (!IsActorListed(s_DropActor)) {
            Logging.Log("[botw-coop] test val : de acteur heeft de lijst verlaten");
            s_DropFrames = 0;
            return;
        }
        if (s_DropFrames > 0) {
            SetActorCharacterPos(s_DropActor, s_DropMtx, false);
            return;
        }
        float p[3];
        GetActorPos(s_DropActor, p);
        Logging.Log("[botw-coop] test val : einde van het vasthouden, de acteur staat op (%.2f, %.2f, %.2f)",
            static_cast<double>(p[0]), static_cast<double>(p[1]), static_cast<double>(p[2]));
    }

    /*
     * Outil de test : points de vie des ennemis de carte proches. Source : decomp 1.5.0,
     * actActor.h : les methodes virtuelles voisines s'appellent m31 et m86/m88, donc
     * getMaxLife() est a la case 30 de la vtable et getLife() (renvoie s32*) a la case 87.
     * A confirmer en 1.9.0 par les valeurs lues (un Bokoblin rouge a 13 points de vie).
     */
    bool GetEnemyLife(std::uintptr_t actor, int& life, int& maxLife, std::uintptr_t& lifePtr) {
        if (s_ActorNameOffset == 0 || !CanRead(actor, 0x850) || Peek<std::uint8_t>(actor + 0x64) != 1)
            return false;
        if (std::strncmp(reinterpret_cast<const char*>(actor + s_ActorNameOffset), "Enemy_", 6) != 0)
            return false;
        const auto& info = exl::util::GetMainModuleInfo();
        const auto inMain = [&](std::uintptr_t p) {
            return p >= info.m_Total.m_Start && p < info.m_Total.m_Start + info.m_Total.m_Size;
        };
        const auto vtable = Peek<std::uintptr_t>(actor);
        if (!inMain(vtable) || !CanRead(vtable, 88 * 8))
            return false;
        const auto fnMax = Peek<std::uintptr_t>(vtable + 30 * 8);
        const auto fnLife = Peek<std::uintptr_t>(vtable + 87 * 8);
        if (!inMain(fnMax) || !inMain(fnLife))
            return false;
        lifePtr = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(fnLife)(actor);
        /* Mesure (essai kw) : le pointeur rendu est dans l'acteur (+0x848 pour les ennemis vus). */
        if (lifePtr < actor || lifePtr >= actor + 0x4000 || !CanRead(lifePtr, 4))
            return false;
        maxLife = reinterpret_cast<int (*)(std::uintptr_t)>(fnMax)(actor);
        life = Peek<std::int32_t>(lifePtr);
        return maxLife > 0 && maxLife < 1000000 && life <= maxLife;
    }

    bool GetWeaponActorBonus(std::uintptr_t actor, WeaponBonus& bonus) {
        /* main+0x7b4ee0 geeft WeaponModifierInfo (acteur + 0xf98), of 0 als het geen wapen is : zo leest het spel hem bij het
           oppakken (main+0xbe13d8) en geeft hem aan itemGet. Het leest van zijn argument alleen de acteur op +8. */
        constexpr std::uintptr_t ModifierOf = 0x7b4ee0;
        if (!IsSupported() || actor == 0 || !CanRead(actor, 0xfa0) || Peek<std::uint8_t>(actor + 0x64) != 1)
            return false;
        const std::uintptr_t accessor[3] = { 0, actor, 0 };
        const auto info = reinterpret_cast<std::uintptr_t (*)(const std::uintptr_t*)>(
            exl::util::GetMainModuleInfo().m_Total.m_Start + ModifierOf)(accessor);
        if (info == 0 || Peek<std::uint32_t>(info) == 0)
            return false;
        bonus.m_Flags = Peek<std::uint32_t>(info);
        bonus.m_Value = Peek<std::int32_t>(info + 4);
        return true;
    }

    bool GetActorLifeValue(std::uintptr_t actor, int& value) {
        /* Case 87 (getLife), comme GetEnemyLife, sans controle du nom. Pour une arme, d'apres
           botw-coop (reverse-engineering.md, « Trading » et paragraphe sur getLife) : sa durabilite
           dans les unites de l'inventaire. */
        if (actor == 0 || !CanRead(actor, 0x850) || Peek<std::uint8_t>(actor + 0x64) != 1)
            return false;
        const auto& info = exl::util::GetMainModuleInfo();
        const auto inMain = [&](std::uintptr_t p) {
            return p >= info.m_Total.m_Start && p < info.m_Total.m_Start + info.m_Total.m_Size;
        };
        const auto vtable = Peek<std::uintptr_t>(actor);
        if (!inMain(vtable) || !CanRead(vtable, 88 * 8))
            return false;
        const auto fnLife = Peek<std::uintptr_t>(vtable + 87 * 8);
        if (!inMain(fnLife))
            return false;
        const auto ptr = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(fnLife)(actor);
        if (ptr < actor || ptr >= actor + 0x4000 || !CanRead(ptr, 4))
            return false;
        value = Peek<std::int32_t>(ptr);
        return true;
    }

    bool SetActorLifeValue(std::uintptr_t actor, int value) {
        /* Meme pointeur que GetActorLifeValue (getLife renvoie s32*, decomp actActor.h) ; la vie des
           ennemis s'ecrit deja ainsi (enemy_life.cpp). Pour une arme : sa durabilite (a verifier par
           relecture apres ramassage, essai gd1). */
        int old = 0;
        if (value <= 0 || !GetActorLifeValue(actor, old))
            return false;
        const auto& info = exl::util::GetMainModuleInfo();
        const auto vtable = Peek<std::uintptr_t>(actor);
        const auto fnLife = Peek<std::uintptr_t>(vtable + 87 * 8);
        if (fnLife < info.m_Total.m_Start || fnLife >= info.m_Total.m_Start + info.m_Total.m_Size)
            return false;
        const auto ptr = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(fnLife)(actor);
        if (ptr < actor || ptr >= actor + 0x4000 || !CanRead(ptr, 4))
            return false;
        *reinterpret_cast<std::int32_t*>(ptr) = value;
        return true;
    }

    int FellTree(std::uintptr_t actor, bool checkOnly) {
        /* Zoals main+0x951a50 : de lijst van het rootobject (acteur+0x558, aantal +0x78, tabel +0x80) bevat het boomobject.
           Het leven op 0 zetten is niet genoeg : dat bekijkt het spel alleen in een beeld met een klap (main+0x950c60), dus
           bleef de boom staan tot iemand hem raakte. Wel elk beeld bekeken (main+0x950bb8) : +0x140, "val om" van een
           andere acteur. Is die gezet, dan start het spel een keer zelf de val (main+0x95157c). */
        constexpr std::uintptr_t TreeVtable = 0x1c71338;
        constexpr std::size_t Actor_Root = 0x558, Actor_NoFall = 0x694, Root_Count = 0x78, Root_Items = 0x80;
        constexpr std::size_t Tree_Pieces = 0x38, Tree_Order = 0x140, Tree_Kind = 0x240, Tree_Ordered = 0x24a, Tree_Fallen = 0x24c;
        int life = 0;
        if (s_Offsets == nullptr || !GetActorLifeValue(actor, life))
            return -1;
        const auto root = Peek<std::uintptr_t>(actor + Actor_Root);
        if (!LooksLikeHeapPtr(root) || !CanReadMemory(root, Root_Items + 8))
            return -2;
        const auto count = Peek<std::uint32_t>(root + Root_Count);
        const auto items = Peek<std::uintptr_t>(root + Root_Items);
        if (count == 0 || count > 64 || !LooksLikeHeapPtr(items) || !CanReadMemory(items, count * sizeof(std::uintptr_t)))
            return -3;
        std::uintptr_t tree = 0;
        for (std::uint32_t i = 0; i < count && tree == 0; i++) {
            const auto item = Peek<std::uintptr_t>(items + i * sizeof(std::uintptr_t));
            if (LooksLikeHeapPtr(item) && CanReadMemory(item, Tree_Fallen + 1) && Peek<std::uintptr_t>(item) == MainBase() + TreeVtable)
                tree = item;
        }
        if (tree == 0)
            return -4;
        if (Peek<std::uint8_t>(tree + Tree_Kind) != 0 || Peek<std::uintptr_t>(tree + Tree_Pieces) == 0)
            return -5; /* stam, stronk of niet om te hakken : het spel zou er geen stronk voor maken */
        if (Peek<std::uint32_t>(actor + Actor_NoFall) != 0)
            return -6; /* het spel weigert de val dan zelf ook */
        if (Peek<std::uint8_t>(tree + Tree_Ordered) != 0 || Peek<std::uint8_t>(tree + Tree_Fallen) != 0)
            return 0;
        if (checkOnly)
            return 1;
        *reinterpret_cast<std::uint8_t*>(tree + Tree_Order) = 1;
        return 1;
    }

    namespace {
        constexpr std::uintptr_t PauseMenuDataMgrSlot = 0x1d67af0;
        constexpr std::uintptr_t ItemList = 0x68;              /* sead::OffsetList : noeud debut/fin, compte +0x10, decalage +0x14 */
        constexpr std::uintptr_t ItemListCount = ItemList + 0x10;

        std::uintptr_t PauseMenuDataMgr() {
            const auto slot = Peek<std::uintptr_t>(MainBase() + PauseMenuDataMgrSlot);
            /* L'emplacement peut etre dans les donnees de main (pas dans le tas) : lisibilite seulement. */
            const auto mgr = slot != 0 && CanRead(slot, 8) ? Peek<std::uintptr_t>(slot) : 0;
            return mgr != 0 && CanRead(mgr, ItemListCount + 8) ? mgr : 0;
        }
    }

    bool IsCooked(int type, const char* name) {
        return type == 8 && std::strncmp(name, "Item_Cook_", 10) == 0;
    }

    bool ReadPouchItem(std::uintptr_t item, PouchEntry& e) {
        if (item == 0 || !CanRead(item, 0xa8))
            return false;
        e = PouchEntry {};
        e.m_Item = item;
        e.m_Type = Peek<std::int32_t>(item + 0x18);
        e.m_Value = Peek<std::int32_t>(item + 0x20);
        e.m_Equipped = Peek<std::uint8_t>(item + 0x24) != 0;
        e.m_InInventory = Peek<std::uint8_t>(item + 0x25) != 0;
        e.m_Bonus.m_Value = Peek<std::int32_t>(item + 0x80);
        e.m_Bonus.m_Flags = Peek<std::uint32_t>(item + 0x88);
        const auto str = Peek<std::uintptr_t>(item + 0x30);
        if (str != 0 && CanRead(str, sizeof(e.m_Name))) {
            std::memcpy(e.m_Name, reinterpret_cast<const void*>(str), sizeof(e.m_Name) - 1);
            e.m_Name[sizeof(e.m_Name) - 1] = '\0';
        }
        if (IsCooked(e.m_Type, e.m_Name)) {
            /* main+0xd92f34 schrijft effect en sterkte als hele getallen in een float. */
            e.m_Cook.m_Hearts = Peek<std::int32_t>(item + 0x80);
            e.m_Cook.m_Seconds = Peek<std::int32_t>(item + 0x84);
            e.m_Cook.m_Price = Peek<std::int32_t>(item + 0x88);
            e.m_Cook.m_Effect = static_cast<std::int32_t>(Peek<float>(item + 0x8c));
            e.m_Cook.m_Level = static_cast<std::int32_t>(Peek<float>(item + 0x90));
        }
        return true;
    }

    void ReadIngredients(std::uintptr_t item, char (&out)[CookIngredients][48]) {
        std::memset(out, 0, sizeof(out));
        if (item == 0 || !CanRead(item, 0xa8))
            return;
        const int count = Peek<std::int32_t>(item + 0x98);
        const auto list = Peek<std::uintptr_t>(item + 0xa0);
        if (count < 1 || count > CookIngredients || list == 0 || !CanRead(list, count * sizeof(std::uintptr_t)))
            return;
        for (int i = 0; i < count; i++) {
            const auto string = Peek<std::uintptr_t>(list + i * sizeof(std::uintptr_t));
            const auto text = string != 0 && CanRead(string, 0x10) ? Peek<std::uintptr_t>(string + 8) : 0;
            if (text != 0 && CanRead(text, sizeof(out[i])))
                std::memcpy(out[i], reinterpret_cast<const void*>(text), sizeof(out[i]) - 1);
        }
    }

    int ReadPouch(PouchEntry* out, int max, std::uint32_t typeMask) {
        /*
         * Liste des objets de PauseMenuDataMgr : sead::OffsetList a +0x68 (noeud de debut/fin : precedent,
         * suivant ; compte a +0x78 ; decalage du noeud dans l'objet a +0x7c). Objet (PouchItem) : noeud a
         * +0x08, type +0x18, valeur +0x20, equipe +0x24, pointeur du nom +0x30, valeur du bonus +0x80,
         * bits du bonus +0x88. D'apres botw-coop (reverse-engineering.md, « PauseMenuDataMgr », mise en
         * page de la decompilation 1.5.0) ; reecrit, a reverifier en jeu (essai wb1).
         */
        if (s_Offsets == nullptr || out == nullptr || max <= 0)
            return -1;
        const auto mgr = PauseMenuDataMgr();
        if (mgr == 0)
            return -1;
        const std::uintptr_t head = mgr + ItemList;
        const int count = Peek<std::int32_t>(mgr + ItemListCount);
        const int offset = Peek<std::int32_t>(mgr + ItemListCount + 4);
        if (count < 0 || count > 1000 || offset != 8)
            return -1;
        int n = 0;
        std::uintptr_t node = Peek<std::uintptr_t>(head + 8);
        for (int guard = 0; node != head && guard <= count; guard++) {
            if (node == 0 || !CanRead(node - 8, 0x90))
                return -1;
            const std::uintptr_t item = node - 8;
            const int type = Peek<std::int32_t>(item + 0x18);
            if (type >= 0 && type < 32 && (typeMask & (1u << type)) != 0 && n < max) {
                if (ReadPouchItem(item, out[n]))
                    n++;
            }
            node = Peek<std::uintptr_t>(node + 8);
        }
        return n;
    }

    int ListPouchWeapons(const char* name, std::uintptr_t* out, int max) {
        /* Meme liste que ReadPouch : adresses des objets (PouchItem) arme, arc ou bouclier (types 0, 1, 3)
           de ce nom. Un objet ajoute prend une place libre de la reserve du jeu : son adresse n'est pas dans
           une liste relevee avant. */
        if (s_Offsets == nullptr || name == nullptr || out == nullptr)
            return -1;
        const auto mgr = PauseMenuDataMgr();
        if (mgr == 0)
            return -1;
        const std::uintptr_t head = mgr + ItemList;
        const int count = Peek<std::int32_t>(mgr + ItemListCount);
        const int offset = Peek<std::int32_t>(mgr + ItemListCount + 4);
        if (count < 0 || count > 1000 || offset != 8)
            return -1;
        int n = 0;
        std::uintptr_t node = Peek<std::uintptr_t>(head + 8);
        for (int guard = 0; node != head && guard <= count; guard++) {
            if (node == 0 || !CanRead(node - 8, 0x90))
                return -1;
            const std::uintptr_t item = node - 8;
            const int type = Peek<std::int32_t>(item + 0x18);
            const auto str = Peek<std::uintptr_t>(item + 0x30);
            if ((type == 0 || type == 1 || type == 3) && str != 0 && CanRead(str, 48)
                && std::strncmp(reinterpret_cast<const char*>(str), name, 47) == 0 && n < max)
                out[n++] = item;
            node = Peek<std::uintptr_t>(node + 8);
        }
        return n;
    }

    std::uintptr_t FindPouchWeapon(const char* name, int value, const WeaponBonus& bonus, bool equipped) {
        /* Meme parcours que ListPouchWeapons ; champs de ReadPouch (valeur +0x20, equipe +0x24, bonus +0x80/+0x88). */
        std::uintptr_t items[64];
        const int n = ListPouchWeapons(name, items, 64);
        for (int i = 0; i < n; i++) {
            const auto item = items[i];
            if (Peek<std::int32_t>(item + 0x20) == value && (Peek<std::uint8_t>(item + 0x24) != 0) == equipped
                    && Peek<std::int32_t>(item + 0x80) == bonus.m_Value && Peek<std::uint32_t>(item + 0x88) == bonus.m_Flags)
                return item;
        }
        return 0;
    }

    std::uintptr_t FindNewPouchWeapon(const char* name, const std::uintptr_t* before, int beforeN) {
        std::uintptr_t now[32];
        const int n = ListPouchWeapons(name, now, 32);
        std::uintptr_t target = 0;
        int fresh = 0;
        for (int i = 0; i < n; i++) {
            bool known = false;
            for (int k = 0; k < beforeN && !known; k++)
                known = before[k] == now[i];
            if (!known) {
                target = now[i];
                fresh++;
            }
        }
        return fresh == 1 ? target : 0;
    }

    bool PatchPouchWeapon(const char* name, const std::uintptr_t* before, int beforeN, int value, const WeaponBonus& bonus,
                          int& oldValue) {
        /*
         * L'arme de ce nom qui n'etait pas dans `before` (relevee avant le ramassage) : la copie tout juste
         * ramassee (relecture Gemini : choisir par la durabilite pouvait viser une arme deja la). Champs de
         * ReadPouch : durabilite +0x20, bonus valeur +0x80, bits +0x88. Exactement une nouvelle, sinon rien.
         */
        oldValue = -1;
        const std::uintptr_t target = FindNewPouchWeapon(name, before, beforeN);
        if (target == 0)
            return false;
        oldValue = Peek<std::int32_t>(target + 0x20);
        if (value > 0)
            *reinterpret_cast<std::int32_t*>(target + 0x20) = value;
        if (bonus.m_Flags != 0) {
            *reinterpret_cast<std::int32_t*>(target + 0x80) = bonus.m_Value;
            *reinterpret_cast<std::uint32_t*>(target + 0x88) = bonus.m_Flags;
        }
        return true;
    }

    /*
     * Tampons de la carte. D'apres botw-coop (reverse-engineering.md, « Map stamps ») ; reecrit et
     * reverifie sur notre image 1.9.0 (capstone, NOTES 5.43) : gestionnaire = global main+0x1e17ef8 ;
     * reserve PtrArray (nombre +0x610, tableau +0x618) ; tampon : icone +0x1c, position +0x28,
     * bits +0x3c (0x10 actif) ; vtable main+0x1cdd340, +0xb8 setPos, +0xc8 setActive ; pose :
     * main+0xd8aaa0(gestionnaire, icone, const Vec3f*, bool) prend le premier tampon inactif,
     * appelle setPos, ecrit l'icone, setActive(true) puis setVisible(true).
     */
    namespace {
        constexpr std::uintptr_t MapMgrGlobal = 0x1e17ef8;
        constexpr std::uintptr_t MapAddStamp = 0xd8aaa0;
        constexpr std::uintptr_t MapStampVtable = 0x1cdd340;
        constexpr int TowerCount = 15;
        constexpr std::uintptr_t MapTowerMask = 0x120;
        std::atomic<std::uint32_t> s_PendingTowerRegions { 0 };

        std::uintptr_t MapMgr() {
            const auto mgr = Peek<std::uintptr_t>(MainBase() + MapMgrGlobal);
            return mgr != 0 && CanRead(mgr, 0x660) ? mgr : 0;
        }

        bool IsMapStamp(std::uintptr_t stamp) {
            return stamp != 0 && CanRead(stamp, 0x40) && Peek<std::uintptr_t>(stamp) == MainBase() + MapStampVtable;
        }

        constexpr std::uintptr_t MapPinVtable = 0x1cdd438;
        constexpr std::uintptr_t MapIconSetVisible = 0xd7b8e4;

        std::uintptr_t MapPinObject(int index) {
            const auto mgr = s_Offsets != nullptr ? MapMgr() : 0;
            if (mgr == 0 || !CanRead(mgr, 0x668))
                return 0;
            const int n = Peek<std::int32_t>(mgr + 0x658);
            const auto arr = Peek<std::uintptr_t>(mgr + 0x660);
            if (index < 0 || n <= index || n > 16 || arr == 0 || !CanRead(arr, static_cast<std::size_t>(n) * 8))
                return 0;
            const auto pin = Peek<std::uintptr_t>(arr + static_cast<std::uintptr_t>(index) * 8);
            return pin != 0 && CanRead(pin, 0x80) && Peek<std::uintptr_t>(pin) == MainBase() + MapPinVtable ? pin : 0;
        }

        HOOK_DEFINE_TRAMPOLINE(RefreshSharedMapTiles) {
            static void Callback(std::uintptr_t terrain) {
                if (s_PendingTowerRegions.load() != 0) {
                    const auto mgr = MapMgr();
                    if (mgr != 0 && Peek<std::uintptr_t>(terrain + 8) == mgr) {
                        const auto pending = s_PendingTowerRegions.exchange(0);
                        const auto visible = Peek<std::uint32_t>(mgr + MapTowerMask);
                        /* Invalide les tuiles du secteur et programme leur rafraichissement
                           pendant le calcul normal de la carte du jeu. */
                        constexpr std::uintptr_t RefreshRegionTiles = 0xdc0dac;
                        using RefreshRegion = void (*)(std::uintptr_t, int, int);
                        const auto refresh = reinterpret_cast<RefreshRegion>(MainBase() + RefreshRegionTiles);
                        for (int region = 0; region < TowerCount; ++region) {
                            if ((pending & visible & (1u << region)) == 0)
                                continue;
                            refresh(terrain, 0, region);
                            refresh(terrain, 1, region);
                            Logging.Log("[botw-coop] kaart : tegels van toren %d bijgewerkt", region + 1);
                        }
                    }
                }
                Orig(terrain);
            }
        };

        void InstallMapTileRefresh() {
            constexpr std::uintptr_t MapTileCalc = 0xdc0c6c;
            RefreshSharedMapTiles::InstallAtOffset(MapTileCalc);
        }
    }

    namespace {
        /*
         * RemoteBomb::calc_ (main+0xa20860) vraagt elk beeld aan main+0xaae620(acteur) of de bom door een treffer moet
         * ontploffen : geraakt door een acteur met het label CanBreakRemoteBomb (crc32 3d2fc55b in main+0xaae65c ; onder
         * andere een andere RemoteBomb en antieke wapens en stralen), aanvalsbit 0x1000 of een bit van de chemie. Dit is
         * de enige aanroep (main+0xa20974). De rune zelf loopt langs AI+0xc8 en komt hier niet voorbij.
         * Nagebouwd in plaats van een trampoline : de reserve van exlaunch is beperkt (plugin/build.sh telt de haken).
         */
        std::atomic<std::uintptr_t> s_ShieldedBombs[ShieldedBombs] {};
        std::atomic<std::uint32_t> s_ShieldedBombHits[ShieldedBombs] {};

        bool BombHitOriginal(std::uintptr_t actor) {
            constexpr std::uintptr_t HasDamage = 0xc38a20, GetDamage = 0xc389b0, HasAttackBit = 0xc3853c, LinkHasTag = 0x120bc60;
            constexpr std::uint32_t CanBreakRemoteBomb = 0x3d2fc55b;
            constexpr std::uintptr_t VtGetChemical = 0x308;
            const auto base = MainBase();
            if (reinterpret_cast<bool (*)(std::uintptr_t)>(base + HasDamage)(actor)) {
                const auto damage = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t, int)>(base + GetDamage)(actor, 0);
                if (damage != 0
                    && (reinterpret_cast<bool (*)(std::uintptr_t, std::uint32_t)>(base + HasAttackBit)(damage, 0x1000)
                        || reinterpret_cast<bool (*)(std::uintptr_t, std::uint32_t)>(base + LinkHasTag)(damage + 0xe8, CanBreakRemoteBomb)))
                    return true;
            }
            const auto getChemical = *reinterpret_cast<const std::uintptr_t*>(*reinterpret_cast<const std::uintptr_t*>(actor) + VtGetChemical);
            const auto chemical = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(getChemical)(actor);
            return chemical != 0 && (*reinterpret_cast<const std::uint8_t*>(chemical + 0xb8) & 2) != 0;
        }

        HOOK_DEFINE_REPLACE(BombHitHook) {
            static bool Callback(std::uintptr_t actor) {
                if (!BombHitOriginal(actor))
                    return false;
                for (int i = 0; i < ShieldedBombs; i++)
                    if (actor == s_ShieldedBombs[i].load(std::memory_order_acquire)) {
                        s_ShieldedBombHits[i].fetch_add(1, std::memory_order_relaxed);
                        return false;
                    }
                return true;
            }
        };

        void InstallBombHit() {
            constexpr std::uintptr_t BombHit = 0xaae620;
            BombHitHook::InstallAtOffset(BombHit);
        }
    }

    void SetShieldedBombs(const std::uintptr_t (&actors)[ShieldedBombs]) {
        for (int i = 0; i < ShieldedBombs; i++)
            s_ShieldedBombs[i].store(actors[i], std::memory_order_release);
    }

    std::uint32_t ShieldedBombHits(int i) {
        return i >= 0 && i < ShieldedBombs ? s_ShieldedBombHits[i].load(std::memory_order_relaxed) : 0;
    }

    bool ChangeStage(const char* map, const char* startPos) {
        /*
         * main+0x12082e0 (const SafeString& carte, const SafeString& point, int, bool) : appelle le
         * pointeur de fonction range a main+0x1e3f520 s'il existe. D'apres botw-coop
         * (reverse-engineering.md, « The game's own stage change ») ; reverifie sur notre image
         * (capstone, NOTES 5.44) : l'action d'evenement de voyage (main+0x616d44) y finit par un saut
         * avec (this+0x58, this+0x68, [this+0x48], false).
         */
        constexpr std::uintptr_t StageChange = 0x12082e0;
        constexpr std::uintptr_t StageChangeFnPtr = 0x1e3f520;
        constexpr std::uintptr_t SafeStringVtableSlot = 0x1d66260;
        if (s_Offsets == nullptr || map == nullptr || startPos == nullptr)
            return false;
        const std::uintptr_t base = MainBase();
        const auto vtSlot = Peek<std::uintptr_t>(base + SafeStringVtableSlot);
        if (vtSlot == 0 || Peek<std::uintptr_t>(base + StageChangeFnPtr) == 0)
            return false;
        struct SafeString {
            std::uintptr_t m_Vtable;
            const char* m_Str;
        };
        /* Chaines et objets statiques : l'evenement du jeu passe des objets qui lui survivent ; on ne
           sait pas si le jeu garde une reference apres l'appel. */
        /* 64 : "MainFieldDungeon/RemainsElectric" fait 32 caracteres ; avec 32 octets, le nom etait coupe en
           "RemainsElectri" et le jeu restait en chargement (essais rn1 a rn4, trouve par Codex, NOTES 5.85).
           Nom trop long : refuse plutot que coupe. */
        static char s_Map[64], s_Pos[48];
        static SafeString s_M, s_P;
        if (std::strlen(map) >= sizeof(s_Map) || std::strlen(startPos) >= sizeof(s_Pos))
            return false;
        std::strncpy(s_Map, map, sizeof(s_Map) - 1);
        std::strncpy(s_Pos, startPos, sizeof(s_Pos) - 1);
        s_M = { vtSlot + 0x10, s_Map };
        s_P = { vtSlot + 0x10, s_Pos };
        Logging.Log("[botw-coop] scenewissel doorgegeven aan het spel : kaart \"%s\", punt \"%s\"", s_Map, s_Pos);
        reinterpret_cast<void (*)(const SafeString&, const SafeString&, int, bool)>(base + StageChange)(s_M, s_P, 0, false);
        return true;
    }

    /* Scherm uit de lijst van het schermbeheer ; 0 : er is geen. */
    static std::uintptr_t ScreenAt(int index) {
        if (s_Offsets == nullptr)
            return 0;
        constexpr std::uintptr_t ScreenManagerSlot = 0x1d66d58;
        const auto slot = Peek<std::uintptr_t>(MainBase() + ScreenManagerSlot);
        if (slot == 0 || !CanRead(slot, sizeof(std::uintptr_t)))
            return 0;
        const auto mgr = Peek<std::uintptr_t>(slot);
        if (mgr == 0 || !CanRead(mgr, 0x38) || Peek<int>(mgr + 0x28) <= index)
            return 0;
        const auto screens = Peek<std::uintptr_t>(mgr + 0x30);
        const auto entry = screens + sizeof(std::uintptr_t) * static_cast<std::uintptr_t>(index);
        if (screens == 0 || !CanRead(entry, sizeof(std::uintptr_t)))
            return 0;
        const auto screen = Peek<std::uintptr_t>(entry);
        return screen != 0 && CanRead(screen, 0xff) ? screen : 0;
    }

    bool IsScreenOpen(int index) {
        /* +0xfe : 0 dicht, 1 gaat open, 2 open (0xf6f0c0), 3 gaat dicht (0xf6f1ac) ; +0xfd is wat er gevraagd is. */
        const auto screen = ScreenAt(index);
        const int state = screen == 0 ? 0 : Peek<std::uint8_t>(screen + 0xfe);
        return state == 1 || state == 2;
    }

    bool IsMapScreenActive() {
        /* Ecran 0x2a consulte par MapMgr (main+0xd88108) et etat de transition
           teste a main+0xf6dbfc. Cet etat peut persister apres la fermeture. */
        constexpr int MapScreenIndex = 0x2a;
        const auto map = ScreenAt(MapScreenIndex);
        return map != 0 && (Peek<std::uint8_t>(map + 0xfe) != 0 || Peek<std::int8_t>(map + 0xfd) >= 1);
    }

    std::uint32_t PauseReasons() {
        /* main+0xd469f8 leest zo « reden n » uit dit woord. */
        return s_Offsets == nullptr ? 0 : Peek<std::uint32_t>(MainBase() + 0x1e1611c);
    }

    bool RequestPause(bool on) {
        /* main+0xd465a8 (beheer, reden, aan) : zet bit `reden` in het verzoekwoord main+0x1e16114 (aan) of +0x1e16118 (uit) ;
           main+0xd459d4 voert het elk beeld uit. Weigert zelf bij een kaartwissel (main+0xc4b468) en zonder geladen kaart
           (main+0xc4e8e0). Het beheer staat op [main+0x1e16128]. Alle 18 aanroepers bekeken : redenen 1 tot 9, nooit 0 ;
           reden 0 heeft in main+0xd459d4 geen eigen gevolgen. */
        constexpr std::uintptr_t PauseMgrPtr = 0x1e16128, Request = 0xd465a8;
        if (s_Offsets == nullptr)
            return false;
        const auto mgr = Peek<std::uintptr_t>(MainBase() + PauseMgrPtr);
        if (mgr == 0 || !CanRead(mgr, 0x38))
            return false;
        return (reinterpret_cast<int (*)(std::uintptr_t, int, bool)>(MainBase() + Request)(mgr, 0, on) & 1) != 0;
    }

    namespace {
        /* uking::SaveSystem* en ksys::gdt::SaveMgr* ; bezig zolang +0x3c, resp. +0x38, niet 0 is (zo leest main+0xd4e618 het). */
        constexpr std::uintptr_t SaveSystemPtr = 0x1e166e8, SaveMgrPtr = 0x1e3b3b8;

        bool ReadSaveSystems(std::uintptr_t& system, std::uintptr_t& mgr) {
            if (s_Offsets == nullptr)
                return false;
            system = Peek<std::uintptr_t>(MainBase() + SaveSystemPtr);
            mgr = Peek<std::uintptr_t>(MainBase() + SaveMgrPtr);
            return LooksLikeHeapPtr(system) && LooksLikeHeapPtr(mgr) && CanRead(system, 0x1b6c) && CanRead(mgr, 0x40);
        }
    }

    SaveActivity ReadSaveActivity() {
        std::uintptr_t system = 0, mgr = 0;
        if (!ReadSaveSystems(system, mgr))
            return {};
        const bool writing = Peek<std::int32_t>(mgr + 0x38) != 0;
        return { writing || Peek<std::int32_t>(system + 0x3c) != 0, writing };
    }

    bool RequestLoad(int slot) {
        /* main+0xc43dc0 (punt, waar) : zo laadt het venster Laden van het menu (main+0xdd05d4) een punt. main+0xc4e2f4 geeft het
           aan de wereld door en weigert zelf als er al een wissel loopt (+0x2a8). De wereld laadt daarna met main+0xd4e888. */
        constexpr std::uintptr_t LoadPoint = 0xc43dc0;
        std::uintptr_t system = 0, mgr = 0;
        if (slot < 0 || slot > 7 || !ReadSaveSystems(system, mgr) || ReadSaveActivity().m_Active)
            return false;
        Logging.Log("[botw-coop] laden : punt %d gevraagd aan het spel", slot);
        reinterpret_cast<void (*)(int, bool)>(MainBase() + LoadPoint)(slot, true);
        return true;
    }

    bool SaveSnapshotStuck() {
        /* ksys::gdt::Manager op [main+0x1e3b188], vlaggen op +0xc18 : bit 1 = kopie gevraagd (main+0xd4d1a0), bit 20 = kopie
           staat vast (gezet in main+0x112c704). De afhandeling na elke opslag (main+0xd4a664) wist bit 20 en zet in dezelfde
           beurt de stand van het opslaan op 0. */
        constexpr std::uintptr_t GdtManagerPtr = 0x1e3b188;
        if (s_Offsets == nullptr)
            return false;
        const auto gdt = Peek<std::uintptr_t>(MainBase() + GdtManagerPtr);
        return LooksLikeHeapPtr(gdt) && CanRead(gdt + 0xc18, 4) && (Peek<std::uint32_t>(gdt + 0xc18) & 0x100002) != 0;
    }

    bool IsSaveBlocked() {
        std::uintptr_t system = 0, mgr = 0;
        return ReadSaveSystems(system, mgr) && (reinterpret_cast<int (*)(std::uintptr_t, bool)>(MainBase() + 0xd4d09c)(system, true) & 1) != 0;
    }

    bool RequestAutoSave(bool soon) {
        /*
         * uking::SaveSystem::invokedAutoSave(this, bool later, bool gebeurtenis) = main+0xd4b2cc, dezelfde weg als de
         * opslagplekken in de wereld (main+0xd4e648). Weigert zelf : bezig, titelscherm, optie AutoSaveOnOff uit, isSaveBlocked
         * (main+0xd4d09c : voor Demo102_0, SaveProhibition, SaveProhibitionArea, camera in de hand), CurrentHart 0 en een
         * filmpje of gesprek. Punt : main+0xd4d658 (automatisch) neemt een leeg of het oudste automatische punt (+0x301), nooit
         * een handmatig. later = false : bij een weigering onthoudt het spel niets.
         * Na het laden weigert het ook : main+0xd4a8e4 zet bit 2 van +0x1b68 en zet +0x1b38 op AutoSaveInterval (seconden x 30), en
         * telt die af (main+0xd4b8d8). Dat is alleen tegen te vaak opslaan. Het spel haalt het bit ook zelf eerder weg
         * (main+0x6299e0 en main+0xe5eab4) ; met soon doen wij dat, en bij een weigering om iets anders zetten we het terug.
         */
        constexpr std::uint16_t AfterLoad = 4;
        constexpr std::uintptr_t InvokedAutoSave = 0xd4b2cc, IsSaveBlocked = 0xd4d09c;
        std::uintptr_t system = 0, mgr = 0;
        if (!ReadSaveSystems(system, mgr))
            return false;
        const auto flags = reinterpret_cast<std::uint16_t*>(system + 0x1b68);
        const bool lift = soon && (*flags & AfterLoad) != 0;
        if (lift)
            *flags = static_cast<std::uint16_t>(*flags & ~AfterLoad);
        const bool ok = (reinterpret_cast<int (*)(std::uintptr_t, bool, bool)>(MainBase() + InvokedAutoSave)(system, false, true) & 1) != 0;
        if (lift && !ok)
            *flags = static_cast<std::uint16_t>(*flags | AfterLoad);
        if (lift && ok)
            Logging.Log("[botw-coop] automatische opslag : het spel wilde na het laden nog %.0f s wachten, niet nodig", static_cast<double>(Peek<float>(system + 0x1b38) / 30.0f));
        static int s_Logs = 0;
        if (ok || s_Logs++ < 60)
            Logging.Log("[botw-coop] automatische opslag : %s (geblokkeerd %d, bezig %d/%d, vlaggen %x)", ok ? "gevraagd" : "het spel weigert",
                reinterpret_cast<int (*)(std::uintptr_t, bool)>(MainBase() + IsSaveBlocked)(system, true) & 1,
                Peek<std::int32_t>(system + 0x3c), Peek<std::int32_t>(mgr + 0x38), Peek<std::uint16_t>(system + 0x1b68));
        return ok;
    }

    bool SteerWorldLoader(const float pos[3]) {
        /* PlacementMgr (main+0x1e954e8). De lader leest main+0x153e684..6d0 : teller +0x288 niet nul -> positie +0x27c in
           plaats van camera en speler ; een negatieve teller loopt elk beeld een op tot 0. Het spel gebruikt dit zelf
           (main+0xd0ed30) en eindigt ook met -8 (main+0xd103c0). Bit 23 van +0x684 : dan kijkt de lader er niet naar. */
        constexpr std::uintptr_t PlacementMgrPtr = 0x1e954e8;
        if (s_Offsets == nullptr)
            return false;
        const auto mgr = Peek<std::uintptr_t>(MainBase() + PlacementMgrPtr);
        if (!LooksLikeHeapPtr(mgr) || !CanRead(mgr + 0x27c, 0x10) || !CanRead(mgr + 0x684, 4))
            return false;
        std::memcpy(reinterpret_cast<void*>(mgr + 0x27c), pos, 12);
        *reinterpret_cast<std::int32_t*>(mgr + 0x288) = -8;
        return ((Peek<std::uint32_t>(mgr + 0x684) >> 23) & 1) == 0;
    }

    bool IsTerrainReady(const float pos[3]) {
        /* Terrein ([main+0x1e96888]+0x170) : 3x3 tegels rond de speler. main+0x13077d0 zet +0x18c op 1, en weer op 0
           zolang een tegel ontbreekt ; +0x150 is de spelerpositie waarvoor dat gold (main+0xc540fc). */
        constexpr std::uintptr_t PhysicsPtr = 0x1e96888;
        if (s_Offsets == nullptr)
            return false;
        const auto physics = Peek<std::uintptr_t>(MainBase() + PhysicsPtr);
        if (!LooksLikeHeapPtr(physics) || !CanRead(physics + 0x170, 8))
            return false;
        const auto terrain = Peek<std::uintptr_t>(physics + 0x170);
        if (!LooksLikeHeapPtr(terrain) || !CanRead(terrain + 0x150, 0x40))
            return false;
        return Peek<std::uint8_t>(terrain + 0x18c) == 1 && std::fabs(Peek<float>(terrain + 0x150) - pos[0]) < 3.0f
            && std::fabs(Peek<float>(terrain + 0x158) - pos[2]) < 3.0f;
    }

    bool IsMapScreenOpen() {
        /* Het schermbeheer zet reden 1 (main+0xe69278) en wist 1 en 2 (main+0xe6b37c, +0xe6b38c). */
        const bool active = IsMapScreenActive();
        const std::uint32_t reasons = active ? PauseReasons() : 0;
        static int s_Logs = 0;
        static bool s_WasActive = false;
        static std::uint32_t s_LastReasons = 0;
        if ((active != s_WasActive || reasons != s_LastReasons) && s_Logs++ < 40)
            Logging.Log("[botw-coop] kaartscherm : %s, pauzeredenen %x", active ? "actief" : "dicht", reasons);
        s_WasActive = active;
        s_LastReasons = reasons;
        return (reasons & PauseMenu) != 0;
    }

    void RevealMapTower(int number) {
        /*
         * BOTW 1.9.0 : la boucle de MapMgr a main+0xd88048 demande a chaque tour si
         * MapTower_NN a change (main+0xd8259c). Quand le jeu observe le changement,
         * il appelle main+0xd82540 : celui-ci marque la tour a jour et pose son bit
         * dans le masque de regions ouvertes de MapMgr (+0x120).
         * Les 15 entrees sont initialisees a main+0xd84200.
         */
        constexpr std::uintptr_t SetTowerVisible = 0xd82540;
        constexpr std::uintptr_t TowerStateVtable = 0x1cdd628;
        if (s_Offsets == nullptr || number < 1 || number > TowerCount)
            return;
        const auto mgr = MapMgr();
        if (mgr == 0)
            return;
        const auto entry = mgr + 0x30 + static_cast<std::uintptr_t>(number - 1) * 0x10;
        if (Peek<std::uintptr_t>(entry) != MainBase() + TowerStateVtable || Peek<int>(entry + 8) != number)
            return;

        const auto bit = 1u << (number - 1);
        if ((Peek<std::uint32_t>(mgr + MapTowerMask) & bit) == 0) {
            reinterpret_cast<void (*)(std::uintptr_t, bool)>(MainBase() + SetTowerVisible)(entry, true);
            Logging.Log("[botw-coop] kaart : toren %d bijgewerkt", number);
        }
        s_PendingTowerRegions.fetch_or(bit);
    }

    int MapStampCount() {
        if (s_Offsets == nullptr)
            return -1;
        const auto mgr = MapMgr();
        if (mgr == 0)
            return -1;
        const int n = Peek<std::int32_t>(mgr + 0x610);
        const auto arr = Peek<std::uintptr_t>(mgr + 0x618);
        return n >= 0 && n <= 1000 && (n == 0 || (arr != 0 && CanRead(arr, static_cast<std::size_t>(n) * 8))) ? n : -1;
    }

    bool ReadMapStamp(int index, MapStamp& out) {
        out = MapStamp {};
        const int n = MapStampCount();
        if (index < 0 || index >= n)
            return false;
        const auto stamp = Peek<std::uintptr_t>(Peek<std::uintptr_t>(MapMgr() + 0x618) + static_cast<std::uintptr_t>(index) * 8);
        if (!IsMapStamp(stamp))
            return false;
        out.m_Object = stamp;
        out.m_Icon = Peek<std::int32_t>(stamp + 0x1c);
        out.m_Pos[0] = Peek<float>(stamp + 0x28);
        out.m_Pos[1] = Peek<float>(stamp + 0x2c);
        out.m_Pos[2] = Peek<float>(stamp + 0x30);
        out.m_Flags = Peek<std::uint32_t>(stamp + 0x3c);
        return true;
    }

    bool AddMapStamp(int icon, const float pos[3]) {
        const auto mgr = s_Offsets != nullptr ? MapMgr() : 0;
        if (mgr == 0)
            return false;
        reinterpret_cast<void (*)(std::uintptr_t, int, const float*, bool)>(MainBase() + MapAddStamp)(mgr, icon, pos, false);
        return true;
    }

    bool SetMapStampPos(std::uintptr_t stamp, const float pos[3]) {
        if (s_Offsets == nullptr || !IsMapStamp(stamp))
            return false;
        const auto fn = Peek<std::uintptr_t>(Peek<std::uintptr_t>(stamp) + 0xb8);
        reinterpret_cast<void (*)(std::uintptr_t, const float*)>(fn)(stamp, pos);
        return true;
    }

    bool SetMapStampActive(std::uintptr_t stamp, bool active) {
        if (s_Offsets == nullptr || !IsMapStamp(stamp))
            return false;
        const auto fn = Peek<std::uintptr_t>(Peek<std::uintptr_t>(stamp) + 0xc8);
        reinterpret_cast<void (*)(std::uintptr_t, bool)>(fn)(stamp, active);
        return true;
    }

    bool SetMapStampIcon(std::uintptr_t stamp, int icon) {
        if (s_Offsets == nullptr || !IsMapStamp(stamp))
            return false;
        *reinterpret_cast<std::int32_t*>(stamp + 0x1c) = icon;
        return true;
    }

    bool ReadMinimapView(MinimapView& out) {
        /*
         * Gelezen in main 1.9.0 : kaartbeheer +0x848 (0 = minimap, 0xd7a964) en +0x850 : +0x28 zoom (0xd7a8f8), elk beeld naar
         * +0x38 toe bewogen (0xdc21dc), +0x60 eenheden per meter (0xd7a95c). Zoom van de minimap : 0,28 of 0,1, en soms 0,045
         * (lijst 0x1daa248, gekozen in 0xdf85c4). AppMap = scherm 0x2a : +0x3bc8 halve breedte van N_IconArea_00 en +0x3bcc
         * schaal van Pa_Map_00 (0xdf7f9c, elk beeld). Gewoon : 79 / (0,28 * 2 * 0,9) = 157 m, zoals gemeten.
         */
        constexpr std::uintptr_t ScreenManager = 0x1e374b8;
        constexpr std::uintptr_t AppMapVtable = 0x1ce8298;
        constexpr std::uint32_t AppMapScreen = 0x2a;
        out = MinimapView {};
        const auto mgr = s_Offsets != nullptr ? MapMgr() : 0;
        if (mgr == 0 || !CanRead(mgr + 0x848, 0x70) || !CanRead(MainBase() + ScreenManager, 8))
            return false;
        const auto screens = Peek<std::uintptr_t>(MainBase() + ScreenManager);
        if (!LooksLikeHeapPtr(screens) || !CanRead(screens + 0x28, 0x10) || Peek<std::uint32_t>(screens + 0x28) <= AppMapScreen)
            return false;
        const auto list = Peek<std::uintptr_t>(screens + 0x30);
        const auto map = list != 0 && CanRead(list + AppMapScreen * 8, 8) ? Peek<std::uintptr_t>(list + AppMapScreen * 8) : 0;
        if (!LooksLikeHeapPtr(map) || !CanRead(map, 8) || Peek<std::uintptr_t>(map) != MainBase() + AppMapVtable || !CanRead(map + 0x3bc8, 8))
            return false;
        out.m_Large = Peek<std::int32_t>(mgr + 0x848) != 0;
        out.m_Scale = Peek<float>(mgr + 0x878);
        out.m_Target = Peek<float>(mgr + 0x888);
        out.m_Base = Peek<float>(mgr + 0x8b0);
        out.m_Radius = Peek<float>(map + 0x3bc8);
        out.m_Pane = Peek<float>(map + 0x3bcc);
        return true;
    }

    int MapPinCount() {
        const auto mgr = s_Offsets != nullptr ? MapMgr() : 0;
        if (mgr == 0 || !CanRead(mgr, 0x668))
            return -1;
        const int n = Peek<std::int32_t>(mgr + 0x658);
        return n >= 0 && n <= 16 ? n : -1;
    }

    bool ReadMapPin(int index, MapStamp& out) {
        out = MapStamp {};
        const auto pin = MapPinObject(index);
        if (pin == 0)
            return false;
        out.m_Object = pin;
        out.m_Icon = Peek<std::int32_t>(pin + 0x1c);
        out.m_Pos[0] = Peek<float>(pin + 0x28);
        out.m_Pos[1] = Peek<float>(pin + 0x2c);
        out.m_Pos[2] = Peek<float>(pin + 0x30);
        out.m_Flags = Peek<std::uint32_t>(pin + 0x3c);
        return true;
    }

    bool PlaceMapPin(int index, const float pos[3]) {
        const auto pin = MapPinObject(index);
        if (pin == 0)
            return false;
        /* Suite de main+0xd8abd8 : setPos, icone (+ bit 0x4000 si elle change), bit 0x8, setActive(true), setVisible(true). */
        const auto vt = Peek<std::uintptr_t>(pin);
        reinterpret_cast<void (*)(std::uintptr_t, const float*)>(Peek<std::uintptr_t>(vt + 0xb8))(pin, pos);
        const int icon = MapPinIconBase + index;
        if (Peek<std::int32_t>(pin + 0x1c) != icon) {
            *reinterpret_cast<std::int32_t*>(pin + 0x1c) = icon;
            *reinterpret_cast<std::uint32_t*>(pin + 0x3c) |= 0x4000;
        }
        *reinterpret_cast<std::uint32_t*>(pin + 0x3c) |= 0x8;
        reinterpret_cast<void (*)(std::uintptr_t, bool)>(Peek<std::uintptr_t>(vt + 0xc8))(pin, true);
        reinterpret_cast<void (*)(std::uintptr_t, bool)>(MainBase() + MapIconSetVisible)(pin, true);
        return true;
    }

    bool RemoveMapPin(int index) {
        const auto pin = MapPinObject(index);
        if (pin == 0)
            return false;
        reinterpret_cast<void (*)(std::uintptr_t, bool)>(Peek<std::uintptr_t>(Peek<std::uintptr_t>(pin) + 0xc8))(pin, false);
        return true;
    }

    bool SavePouchToGameData() {
        /*
         * uking::ui::PauseMenuDataMgr::saveToGameData(this, const OffsetList<PouchItem>&) a main+0xd92954 : trouve
         * dans itemGet (main+0xd921bc, ci-dessous) desassemble sur notre image 1.9.0 (essai du 2026-11-21) ; la
         * sequence y suit la decomp (uiPauseMenuDataMgr.cpp, itemGet) : verrou mCritSection (this+0x28, main+0xeaff08),
         * reportDebug("PouchGet"), addToPouch (main+0xd92488, liste this+0x68), puis saveToGameData(this, this+0x68),
         * puis deverrouillage (main+0xeaff18). 23 appelants (decomp : ~17 sites). Recopie l'inventaire dans les
         * drapeaux de sauvegarde (PorchSword_* ...) : sans cela, un bonus ecrit apres le ramassage etait perdu au
         * rechargement d'une sauvegarde (essai gd9). Fil du jeu.
         */
        constexpr std::uintptr_t SaveToGameData = 0xd92954;
        constexpr std::uintptr_t CritLock = 0xeaff08;
        constexpr std::uintptr_t CritUnlock = 0xeaff18;
        if (s_Offsets == nullptr)
            return false;
        const auto mgr = PauseMenuDataMgr();
        if (mgr == 0)
            return false;
        const std::uintptr_t base = MainBase();
        reinterpret_cast<void (*)(std::uintptr_t)>(base + CritLock)(mgr + 0x28);
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t)>(base + SaveToGameData)(mgr, mgr + ItemList);
        reinterpret_cast<void (*)(std::uintptr_t)>(base + CritUnlock)(mgr + 0x28);
        return true;
    }

    namespace {
        /* Adressen van 1.9.0, gelezen in dumps/main_1.9.0.bin op 2026-12-22 (nog niet in het spel gezien). */
        constexpr std::uintptr_t PouchLock = 0xeaff08, PouchUnlock = 0xeaff18;   /* zie SavePouchToGameData */
        constexpr std::uintptr_t PouchUpdateInfo = 0xd90898;     /* updateInventoryInfo(mgr, lijst) */
        constexpr std::uintptr_t PouchSave = 0xd92954;           /* saveToGameData(mgr, lijst) ; slaat +0x25 == 0 over */
        constexpr std::uintptr_t PouchRemoveUnused = 0xd97f68;   /* removeItemsNotInInventory(mgr), neemt zelf het slot */
        constexpr std::uintptr_t PouchCannotGet = 0xd91198;      /* cannotGetItem(mgr, naam, aantal) */
        constexpr std::uintptr_t PouchCookItemGet = 0xd92e3c;    /* cookItemGet(mgr, CookItem) */
        constexpr std::uintptr_t PouchLastAdded = 0x44488;
        constexpr std::uintptr_t PouchGrabbed = 0x444a0;         /* 5 x 0x10 : PouchItem*, twee bytes */
        constexpr std::uintptr_t PouchForQuest = 0x447d8;
        constexpr std::uintptr_t PouchStringVtable = 0x1d66260;

        struct PouchString {
            std::uintptr_t m_Vtable = 0;
            const char* m_Str = "";
        };

        /* CookItem van het spel (0x228) : naam, 5 ingredienten van 0x58, leven, tijd, prijs, effect, sterkte. */
        struct CookItem {
            PouchString m_Name;
            std::uint8_t m_Pad[0x48] = {};
            struct Ingredient {
                PouchString m_Name;
                std::uint8_t m_Pad[0x48] = {};
            } m_Ingredients[CookIngredients];
            float m_Life = 0.0f;           /* +0x210 */
            std::int32_t m_Time = 0;
            std::int32_t m_Price = 0;
            std::int32_t m_Effect = -1;    /* +0x21c */
            float m_Level = 0.0f;
            std::uint32_t m_Critical = 0;
        };
        static_assert(sizeof(CookItem) == 0x228 && offsetof(CookItem, m_Life) == 0x210);
    }

    TakeResult TakePouchItem(const PouchEntry& want, int count, bool cleanup) {
        const auto mgr = s_Offsets != nullptr ? PauseMenuDataMgr() : 0;
        if (count < 1 || mgr == 0 || !CanRead(mgr + PouchGrabbed, 5 * 0x10))
            return TakeResult::Missing;
        const std::uintptr_t head = mgr + ItemList, base = MainBase();
        const bool cooked = IsCooked(want.m_Type, want.m_Name);
        /* Van de sleutelvoorwerpen (type 9) stapelen Korokzaadjes (label CanStack in ActorInfo.product.sbyml). */
        const bool stack = want.m_Type == 2 || want.m_Type == 7 || (want.m_Type == 8 && !cooked)
            || std::strcmp(want.m_Name, "Obj_KorokNuts") == 0;
        TakeResult result = TakeResult::Missing;
        reinterpret_cast<void (*)(std::uintptr_t)>(base + PouchLock)(mgr + 0x28);
        const int entries = Peek<std::int32_t>(mgr + ItemListCount);
        const bool sane = entries >= 0 && entries <= 1000 && Peek<std::int32_t>(mgr + ItemListCount + 4) == 8;
        std::uintptr_t node = sane ? Peek<std::uintptr_t>(head + 8) : head;
        for (int guard = 0; result != TakeResult::Taken && node != head && guard <= entries; guard++) {
            PouchEntry e;
            if (node == 0 || !ReadPouchItem(node - 8, e))
                break;
            const std::uintptr_t item = node - 8;
            node = Peek<std::uintptr_t>(node + 8);
            if (!e.m_InInventory || e.m_Type != want.m_Type || std::strcmp(e.m_Name, want.m_Name) != 0)
                continue;
            if (stack ? e.m_Value - (e.m_Equipped ? 1 : 0) < count
                      : e.m_Equipped || (cooked ? !(e.m_Cook == want.m_Cook) : e.m_Value != want.m_Value)
                            || (want.m_Type <= 3 && (e.m_Bonus.m_Flags != want.m_Bonus.m_Flags || e.m_Bonus.m_Value != want.m_Bonus.m_Value)))
                continue;
            bool held = false;
            for (int i = 0; i < 5; i++)
                held |= Peek<std::uintptr_t>(mgr + PouchGrabbed + i * 0x10) == item;
            if (held && !(stack && e.m_Value > count)) {   /* blijft er iets over, dan blijft de verwijzing van zijn handen geldig */
                result = TakeResult::Held;
                continue;
            }
            const int left = stack ? e.m_Value - count : 0;
            *reinterpret_cast<std::int32_t*>(item + 0x20) = left;
            if (left == 0) {
                *reinterpret_cast<std::uint8_t*>(item + 0x24) = 0;
                *reinterpret_cast<std::uint8_t*>(item + 0x25) = 0;
            }
            reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t)>(base + PouchUpdateInfo)(mgr, head);
            reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t)>(base + PouchSave)(mgr, head);
            result = TakeResult::Taken;
        }
        reinterpret_cast<void (*)(std::uintptr_t)>(base + PouchUnlock)(mgr + 0x28);
        if (result == TakeResult::Taken && cleanup)
            reinterpret_cast<int (*)(std::uintptr_t)>(base + PouchRemoveUnused)(mgr);
        return result;
    }

    bool FindPouchStack(const char* name, PouchEntry& out) {
        const auto mgr = s_Offsets != nullptr ? PauseMenuDataMgr() : 0;
        if (mgr == 0)
            return false;
        const std::uintptr_t head = mgr + ItemList;
        const int entries = Peek<std::int32_t>(mgr + ItemListCount);
        if (entries < 0 || entries > 1000 || Peek<std::int32_t>(mgr + ItemListCount + 4) != 8)
            return false;
        std::uintptr_t node = Peek<std::uintptr_t>(head + 8);
        for (int guard = 0; node != head && guard <= entries; guard++) {
            if (node == 0 || !CanRead(node - 8, 0x90))
                return false;
            if (ReadPouchItem(node - 8, out) && out.m_InInventory && std::strcmp(out.m_Name, name) == 0)
                return true;
            node = Peek<std::uintptr_t>(node + 8);
        }
        return false;
    }

    bool CannotGetItem(const char* name, int count) {
        const auto mgr = s_Offsets != nullptr ? PauseMenuDataMgr() : 0;
        const auto vtable = Peek<std::uintptr_t>(MainBase() + PouchStringVtable);
        if (mgr == 0 || vtable == 0)
            return true;
        const PouchString str { vtable + 0x10, name };
        return reinterpret_cast<bool (*)(std::uintptr_t, const PouchString&, int)>(MainBase() + PouchCannotGet)(mgr, str, count);
    }

    bool IsPouchTemporary() {
        if (coop::minigame_guard::Isolated())
            return true; /* ook die tas is straks weg */
        const auto mgr = s_Offsets != nullptr ? PauseMenuDataMgr() : 0;
        return mgr != 0 && CanRead(mgr + PouchForQuest, 1) && Peek<std::uint8_t>(mgr + PouchForQuest) != 0;
    }

    bool AddCookedItem(const char* name, const CookData& cook, const char (&ingredients)[CookIngredients][48], int& before, int& after) {
        before = after = -1;
        const auto mgr = s_Offsets != nullptr ? PauseMenuDataMgr() : 0;
        const auto vtable = Peek<std::uintptr_t>(MainBase() + PouchStringVtable);
        if (mgr == 0 || vtable == 0)
            return false;
        CookItem item;
        item.m_Name = { vtable + 0x10, name };
        for (int i = 0; i < CookIngredients; i++)
            item.m_Ingredients[i].m_Name = { vtable + 0x10, ingredients[i] };
        item.m_Life = static_cast<float>(cook.m_Hearts);
        item.m_Time = cook.m_Seconds;
        item.m_Price = cook.m_Price;
        item.m_Effect = cook.m_Effect;
        item.m_Level = static_cast<float>(cook.m_Level);
        before = Peek<std::int32_t>(mgr + ItemListCount);
        reinterpret_cast<void (*)(std::uintptr_t, const CookItem&)>(MainBase() + PouchCookItemGet)(mgr, item);
        after = Peek<std::int32_t>(mgr + ItemListCount);
        return true;
    }

    void SetLastAddedValue(const char* name, int value) {
        const auto mgr = s_Offsets != nullptr ? PauseMenuDataMgr() : 0;
        PouchEntry e;
        if (mgr == 0 || !CanRead(mgr + PouchLastAdded, 8) || !ReadPouchItem(Peek<std::uintptr_t>(mgr + PouchLastAdded), e)
            || std::strcmp(e.m_Name, name) != 0 || e.m_Value == value)
            return;
        *reinterpret_cast<std::int32_t*>(e.m_Item + 0x20) = value;
    }

    bool EquipPouchItem(std::uintptr_t item) {
        /*
         * 1.9.0, zo doet het snelmenu het (main+0xe25b00) : eerst main+0xd9a4e0(tas, PouchItem*), die zet "uitgerust" (+0x24), haalt dat bij
         * de rest van dezelfde soort weg en werkt de gegevens bij ; hij neemt zelf het slot van de tas. Daarna, behalve bij pijlen,
         * main+0xe88fb0(PouchItem*, naam van het scherm) : die laat Link het ook echt dragen.
         */
        const auto mgr = s_Offsets != nullptr ? PauseMenuDataMgr() : 0;
        const auto vtable = Peek<std::uintptr_t>(MainBase() + PouchStringVtable);
        PouchEntry e;
        if (mgr == 0 || vtable == 0 || item == 0 || !ReadPouchItem(item, e) || !e.m_InInventory || e.m_Type < 1 || e.m_Type > 3)
            return false;
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t)>(MainBase() + 0xd9a4e0)(mgr, item);
        if (e.m_Type != 2) {
            const PouchString screen { vtable + 0x10, "MainShortCut_00Screen" };
            reinterpret_cast<void (*)(std::uintptr_t, const PouchString&)>(MainBase() + 0xe88fb0)(item, screen);
        }
        return ReadPouchItem(item, e) && e.m_Equipped;
    }

    /*
     * 1.9.0. RuneMgr = *(main+0x1e0cd40), gekozen rune s32 op +0x240 (main+0xb33da8), bewaard in de vlag PlayerEquipItemType (begint op -1).
     * main+0xe25c74 : het snelmenu voor runes gaat bij -1 niet open. main+0xe7ffc0(rune, 0) : heeft de speler hem ? main+0xb33d6c : kiezen.
     */
    int SelectedRune() {
        const auto mgr = s_Offsets != nullptr ? Peek<std::uintptr_t>(MainBase() + 0x1e0cd40) : 0;
        return mgr == 0 || !CanRead(mgr, 0x250) ? -2 : Peek<std::int32_t>(mgr + 0x240);
    }

    int SelectFirstRune() {
        if (SelectedRune() == -2)
            return -1;
        for (int rune = 0; rune <= 6; rune++)
            if (reinterpret_cast<bool (*)(int, int)>(MainBase() + 0xe7ffc0)(rune, 0)) {
                reinterpret_cast<void (*)(std::uintptr_t, int)>(MainBase() + 0xb33d6c)(Peek<std::uintptr_t>(MainBase() + 0x1e0cd40), rune);
                return rune;
            }
        return -1;
    }

    bool FinishEquip() {
        /*
         * 1.9.0. main+0xe88fb0 zet een verzoek in *(main+0x1e0c998) : per plek (zwaard 0, schild 1, boog 2) staat op +0x98 + plek * 0x68 +
         * 0x50 een stand, 1 gevraagd, 2 gemaakt. main+0xb249d4 : is alles gemaakt ? Link haalt ze op in main+0xcdba80 (zijn vtable + 0xb58),
         * maar alleen als bit 0x20 van Link + 0xc98 aan staat (main+0xcd084c). Wie de tas niet via een menu wisselt moet dat bit zelf
         * zetten, onder het slot van Link + 0xc58 : zo doen de gebeurtenissen van het spel het (main+0x6227b4). Zonder dat bit zegt de tas de nieuwe
         * boog en schiet Link door met de oude (gezien 26-12-2026 : drie pijlen per schot met een boog die er een schiet).
         */
        constexpr std::uintptr_t Creator = 0x1e0c998, AllMade = 0xb249d4, TakeThem = 0xcdba80, Lock = 0xeaff08, Unlock = 0xeaff18;
        PlayerState st;
        const std::uintptr_t base = MainBase();
        const auto mgr = s_Offsets != nullptr ? Peek<std::uintptr_t>(base + Creator) : 0;
        if (mgr == 0 || !CanRead(mgr, 0x300))
            return true;
        bool open = false;
        for (std::uintptr_t slot = 0; slot < 3; slot++)
            open |= Peek<std::int32_t>(mgr + 0x98 + slot * 0x68 + 0x50) != 0;
        if (!open)
            return true;
        if (PauseReasons() != 0 || !ReadPlayer(st) || st.m_PlayerActor == 0 || !CanRead(st.m_PlayerActor, 0xca0)
            || !reinterpret_cast<bool (*)(std::uintptr_t)>(base + AllMade)(mgr))
            return false;
        const auto vtable = Peek<std::uintptr_t>(st.m_PlayerActor);
        if (vtable == 0 || !CanRead(vtable + 0xb58, 8) || Peek<std::uintptr_t>(vtable + 0xb58) != base + TakeThem) {
            static bool s_Told = false;
            if (!s_Told)
                Logging.Log("[botw-coop] uitrusten : Link is hier een andere soort speler, het spel moet het zelf doen");
            s_Told = true;
            return false;
        }
        reinterpret_cast<void (*)(std::uintptr_t)>(base + Lock)(st.m_PlayerActor + 0xc58);
        *reinterpret_cast<std::uint32_t*>(st.m_PlayerActor + 0xc98) |= 0x20;
        reinterpret_cast<void (*)(std::uintptr_t)>(base + Unlock)(st.m_PlayerActor + 0xc58);
        return false;
    }

#ifdef COOP_TEST_KIT
    bool EquipArrow(const char* name) {
        static PouchEntry s_Entries[16];
        const int n = ReadPouch(s_Entries, 16, 1u << 2);
        bool found = false;
        for (int i = 0; i < n; i++)
            found |= std::strcmp(s_Entries[i].m_Name, name) == 0 && s_Entries[i].m_Value > 0;
        for (int i = 0; i < n && found; i++)
            *reinterpret_cast<std::uint8_t*>(s_Entries[i].m_Item + 0x24) = std::strcmp(s_Entries[i].m_Name, name) == 0;
        return found;
    }
#endif

#ifdef COOP_TEST_REMOVE_EQUIPPED
    /* Essai (NOTES 6.06) : retire l'arme equipee (type 0) par le meme chemin que le doublon d'un ramassage simultane. */
    void DebugRemoveEquippedWeapon() {
        const auto mgr = PauseMenuDataMgr();
        if (mgr == 0)
            return;
        PouchEntry entries[64];
        const int n = ReadPouch(entries, 64, 1u << 0);
        for (int i = 0; i < n; i++) {
            if (!entries[i].m_Equipped)
                continue;
            std::uintptr_t items[32];
            const int k = ListPouchWeapons(entries[i].m_Name, items, 32);
            for (int j = 0; j < k; j++) {
                if (Peek<std::uint8_t>(items[j] + 0x24) == 0)
                    continue;
                int before = -1, after = -1;
                const bool ok = RemoveInventoryItem(entries[i].m_Name, items[j], before, after);
                Logging.Log("[botw-coop] test uitgerust wapen : %s weggehaald %s (objecten %d -> %d)", entries[i].m_Name, ok ? "JA" : "NEE",
                    before, after);
                return;
            }
        }
        Logging.Log("[botw-coop] test uitgerust wapen : geen uitgerust wapen gevonden (%d wapens)", n);
    }
#endif

    bool RemoveInventoryItem(const char* name, std::uintptr_t target, int& before, int& after, std::uintptr_t* removed) {
        /*
         * uking::ui::PauseMenuDataMgr::removeItem(this, const SafeString& nom) a main+0xd93320 : fonction qui cite
         * "PouchDelete" et appelle saveToGameData, desassemblee sur notre image 1.9.0 (2026-11-21) ; sa sequence
         * suit la decomp (uiPauseMenuDataMgr.cpp, removeItem) : verrou this+0x28, parcours de la liste this+0x68,
         * premier objet de ce nom NON equipe (octet +0x24 nul), objet empilable (etiquette CanStack, hachage
         * 0x9b44906f) de valeur >= 2 : valeur - 1, sinon objet detruit (main+0xd95d0c), reportDebug("PouchDelete"),
         * saveToGameData, deverrouillage.
         * target (arme, arc, bouclier) : l'objet precis a retirer. removeItem prenant le premier non equipe de ce
         * nom, on echange d'abord sa durabilite (+0x20) et son bonus (+0x80, +0x88) avec ceux de target : c'est
         * bien la copie en trop qui disparait. target equipe : removeWeaponIfEquipped (ci-dessous). Fil du jeu.
         */
        constexpr std::uintptr_t RemoveItem = 0xd93320;
        constexpr std::uintptr_t SafeStringVtableSlot = 0x1d66260;
        constexpr std::uintptr_t CritLock = 0xeaff08;    /* voir SavePouchToGameData */
        constexpr std::uintptr_t CritUnlock = 0xeaff18;
        before = after = -1;
        if (removed != nullptr)
            *removed = 0;
        if (s_Offsets == nullptr || name == nullptr || name[0] == '\0')
            return false;
        const std::uintptr_t base = MainBase();
        const auto mgr = PauseMenuDataMgr();
        const auto vtSlot = Peek<std::uintptr_t>(base + SafeStringVtableSlot);
        if (mgr == 0 || vtSlot == 0)
            return false;
        if (target != 0) {
            std::uintptr_t items[32];
            const int n = ListPouchWeapons(name, items, 32);
            std::uintptr_t first = 0;
            bool listed = false;
            for (int i = 0; i < n; i++) {
                listed |= items[i] == target;
                if (first == 0 && Peek<std::uint8_t>(items[i] + 0x24) == 0)
                    first = items[i];
            }
            if (!listed)
                return false;
            if (Peek<std::uint8_t>(target + 0x24) != 0) {
                /*
                 * target equipe (le jeu equipe d'office une arme ramassee les mains vides, NOTES 5.97) : removeItem ne
                 * prend jamais un objet equipe. uking::ui::PauseMenuDataMgr::removeWeaponIfEquipped(this, const
                 * SafeString&) a main+0xd93658 (NOTES 6.06) : en 1.5.0 elle suit removeItem (decomp
                 * data/uking_functions.csv, 0x970a04 apres 0x9704bc) ; en 1.9.0, la fonction qui suit removeItem prend
                 * le verrou this+0x28, verifie le joueur (main+0xcc6fd0), parcourt la liste this+0x68 et retient le
                 * premier objet de ce nom dont l'octet +0x24 (equipe) est non nul, puis le detruit. Un seul objet est
                 * equipe par type : c'est target.
                 */
                constexpr std::uintptr_t RemoveWeaponIfEquipped = 0xd93658;
                struct SafeString {
                    std::uintptr_t m_Vtable;
                    const char* m_Str;
                } eq { vtSlot + 0x10, name };
                if (removed != nullptr)
                    *removed = target;
                before = Peek<std::int32_t>(mgr + ItemListCount);
                reinterpret_cast<void (*)(std::uintptr_t, const SafeString&)>(base + RemoveWeaponIfEquipped)(mgr, eq);
                after = Peek<std::int32_t>(mgr + ItemListCount);
                if (after >= before)
                    return false;
                /* L'arme reste sinon dans la main de Link (essai ue1). On retire aussi l'acteur tenu (essai ue2 : retire,
                   plus d'arme au menu, pas de plantage) : le plus proche de ce nom porte par Link, c'est-a-dire a moins de
                   0,9 m de son axe et entre 0,3 et 2,2 m au-dessus de ses pieds, comme le releve des objets portes
                   (weapons.cpp, MaxFlat/MinHeight/MaxHeight). Un objet de ce nom pose au sol n'est jamais pris
                   (relecture Codex). */
                PlayerState st;
                if (ReadPlayer(st)) {
                    std::uintptr_t held = 0;
                    float best = 1e9f;
                    ForEachActor([&](std::uintptr_t actor) {
                        if (std::strncmp(reinterpret_cast<const char*>(actor + s_ActorNameOffset), name, 63) != 0)
                            return false;
                        float p[3];
                        GetActorPos(actor, p);
                        const float dx = p[0] - st.m_Pos[0], dz = p[2] - st.m_Pos[2], dy = p[1] - st.m_Pos[1];
                        const float flat = dx * dx + dz * dz;
                        if (flat > 0.9f * 0.9f || dy < 0.30f || dy > 2.2f)
                            return false;
                        if (flat < best) {
                            best = flat;
                            held = actor;
                        }
                        return false;
                    });
                    const bool gone = held != 0 && DeleteActor(held);
                    Logging.Log("[botw-coop] object op de grond : uitgerust wapen %s uit de inventaris gehaald, vastgehouden acteur %s", name,
                        held == 0 ? "niet gevonden" : gone ? "weggehaald" : "NIET weggehaald");
                }
                return true;
            }
            if (first == 0)
                return false;
            if (removed != nullptr)
                *removed = first;  /* c'est cet objet que removeItem detruit (il prend les valeurs de target) */
            if (first != target) {
                /* Echange sous le verrou du jeu (relecture Gemini), relache avant removeItem qui le reprend. */
                reinterpret_cast<void (*)(std::uintptr_t)>(base + CritLock)(mgr + 0x28);
                const auto v = Peek<std::int32_t>(target + 0x20);
                const auto bv = Peek<std::int32_t>(target + 0x80);
                const auto bf = Peek<std::uint32_t>(target + 0x88);
                *reinterpret_cast<std::int32_t*>(target + 0x20) = Peek<std::int32_t>(first + 0x20);
                *reinterpret_cast<std::int32_t*>(target + 0x80) = Peek<std::int32_t>(first + 0x80);
                *reinterpret_cast<std::uint32_t*>(target + 0x88) = Peek<std::uint32_t>(first + 0x88);
                *reinterpret_cast<std::int32_t*>(first + 0x20) = v;
                *reinterpret_cast<std::int32_t*>(first + 0x80) = bv;
                *reinterpret_cast<std::uint32_t*>(first + 0x88) = bf;
                reinterpret_cast<void (*)(std::uintptr_t)>(base + CritUnlock)(mgr + 0x28);
            }
        }
        struct SafeString {
            std::uintptr_t m_Vtable;
            const char* m_Str;
        } str { vtSlot + 0x10, name };
        before = Peek<std::int32_t>(mgr + ItemListCount);
        reinterpret_cast<void (*)(std::uintptr_t, const SafeString&)>(base + RemoveItem)(mgr, str);
        after = Peek<std::int32_t>(mgr + ItemListCount);
        /* Arme : une entree de moins. Pile : meme nombre d'entrees (un exemplaire de moins), on ne peut pas
           le distinguer ici ; l'appelant relit le nombre. */
        return target == 0 || after < before;
    }

    namespace {
        /* PlayerInfo en de meters : adressen bij SetPlayerVitals. 0 = nog geen speler. */
        std::uintptr_t PlayerInfo(std::uintptr_t base) {
            const auto info = Peek<std::uintptr_t>(base + 0x1e13ed0);
            return info != 0 && CanRead(info, 0xb0) && Peek<std::uintptr_t>(info + 0x60) != 0 ? info : 0;
        }

        void RefreshMeters(std::uintptr_t base) {
            const auto hud = Peek<std::uintptr_t>(base + 0x1e39700);
            if (hud == 0 || !CanRead(hud + 0xc0, 8))
                return;
            const auto gauge = Peek<std::uintptr_t>(hud + 0xc0);
            if (gauge == 0 || !CanRead(gauge, 8))
                return;
            const auto vt = Peek<std::uintptr_t>(gauge);
            if (vt == 0 || !CanRead(vt + 0x110, 8))
                return;
            reinterpret_cast<void (*)(std::uintptr_t)>(Peek<std::uintptr_t>(vt + 0x110))(gauge);
        }
    }

    bool SetMaxHearts(int quarters) {
        const std::uintptr_t base = MainBase();
        const auto info = PlayerInfo(base);
        if (info == 0)
            return false;
        reinterpret_cast<void (*)(std::uintptr_t, int)>(base + 0xcc70e4)(info, quarters);
        RefreshMeters(base);
        const int maxLife = reinterpret_cast<int (*)(std::uintptr_t)>(base + 0xcc70cc)(info);
        if (maxLife > 0)
            reinterpret_cast<void (*)(std::uintptr_t, int)>(base + 0xcc7150)(info, maxLife); /* vol, zoals bij een container */
        RefreshMeters(base);
        return true;
    }

    bool ReadPlayerMaxima(Maxima& out) {
        const std::uintptr_t base = MainBase();
        const auto info = s_Offsets != nullptr ? PlayerInfo(base) : 0;
        if (info == 0 || !CanRead(info + 0xa0, 0xc))
            return false;
        /* Dezelfde lezers als main+0xcc7124 en main+0xcc74b0, waarmee het spel de kopie na het laden vult. */
        out.m_Hearts = reinterpret_cast<int (*)(bool)>(base + 0xd37ac0)(false);
        out.m_Stamina = static_cast<int>(reinterpret_cast<float (*)(bool)>(base + 0xd38750)(false));
        out.m_UsedHearts = static_cast<int>(Peek<float>(info + 0xa0));
        out.m_UsedStamina = static_cast<int>(Peek<float>(info + 0xa8));
        return out.m_Hearts > 0 && out.m_Stamina > 0;
    }

    bool SetPlayerVitals(int maxHeartQuarters, float staminaMax) {
        /*
         * PlayerInfo (instance *(main+0x1e13ed0), Link a +0x60), gelezen op onze image 1.9.0 (20-12-2026) in de
         * functie van het Godinnenbeeld (main+0xbe16c0) : setMaxHearts(info, kwarten) main+0xcc70e4 (vlag
         * MaxHartValue + kopie +0xa0), setLife(info, n) main+0xcc7150, getActorMaxLife main+0xcc70cc ;
         * setStaminaMax(info, f) main+0xcc7474 (vlag StaminaMax + kopie +0xa8), setStamina(info, f) main+0xcc74d8 (Link +0x186c),
         * setStaminaCurrentMax(info, f) main+0xcc7410. Daarna ververst het spel de meters : *(main+0x1e39700)->+0xc0,
         * vtable +0x110.
         */
        const std::uintptr_t base = MainBase();
        const auto info = PlayerInfo(base);
        if (info == 0)
            return false;
        /* Wat er in de vlag stond (lezer main+0xd38750) : na opslaan en opnieuw laden hoort dat de hele waarde te zijn. */
        const int was = static_cast<int>(reinterpret_cast<float (*)(bool)>(base + 0xd38750)(false));
        reinterpret_cast<void (*)(std::uintptr_t, int)>(base + 0xcc70e4)(info, maxHeartQuarters);
        reinterpret_cast<void (*)(std::uintptr_t, float)>(base + 0xcc7474)(info, staminaMax);
        RefreshMeters(base);
        const int maxLife = reinterpret_cast<int (*)(std::uintptr_t)>(base + 0xcc70cc)(info);
        if (maxLife > 0)
            reinterpret_cast<void (*)(std::uintptr_t, int)>(base + 0xcc7150)(info, maxLife);
        reinterpret_cast<void (*)(std::uintptr_t, float)>(base + 0xcc74d8)(info, staminaMax);
        reinterpret_cast<void (*)(std::uintptr_t, float)>(base + 0xcc7410)(info, staminaMax);
        RefreshMeters(base);
        Logging.Log("[botw-coop] vitals : max %d kwarten (leven %d), stamina %d (in de save stond %d)", maxHeartQuarters, maxLife,
            static_cast<int>(staminaMax), was);
        return true;
    }

    namespace {
        Vitals ReadVitalsAt(std::uintptr_t info) {
            return { static_cast<int>(Peek<float>(info + 0xa0)), Peek<float>(info + 0xa8), Peek<float>(info + 0xa4) };
        }
    }

    bool ReadVitals(Vitals& out) {
        const auto info = s_Offsets != nullptr ? PlayerInfo(MainBase()) : 0;
        if (info == 0)
            return false;
        out = ReadVitalsAt(info);
        return true;
    }

    bool SetTemporaryVitals(int maxHeartQuarters, float staminaMax) {
        const std::uintptr_t base = MainBase();
        const auto info = s_Offsets != nullptr ? PlayerInfo(base) : 0;
        if (info == 0)
            return false;
        *reinterpret_cast<float*>(info + 0xa0) = static_cast<float>(maxHeartQuarters);
        *reinterpret_cast<float*>(info + 0xa4) = staminaMax;
        *reinterpret_cast<float*>(info + 0xa8) = staminaMax;
        reinterpret_cast<void (*)(std::uintptr_t, int)>(base + 0xcc7150)(info, maxHeartQuarters);
        reinterpret_cast<void (*)(std::uintptr_t, float)>(base + 0xcc74d8)(info, staminaMax);
        RefreshMeters(base);
        return true;
    }

#ifdef COOP_REMOTE_PAD
    void TestDie() {
        const std::uintptr_t base = MainBase();
        const auto info = s_Offsets != nullptr ? PlayerInfo(base) : 0;
        if (info != 0)
            reinterpret_cast<void (*)(std::uintptr_t, int)>(base + 0xcc7150)(info, 0);
        Logging.Log("[botw-coop] test : leven op nul");
    }

    void TestVitals(bool extra) {
        const std::uintptr_t base = MainBase();
        const auto info = s_Offsets != nullptr ? PlayerInfo(base) : 0;
        if (info == 0)
            return;
        const Vitals now = ReadVitalsAt(info);
        const int life = extra ? now.m_Hearts + 8 : now.m_Hearts / 2;
        const float stamina = extra ? now.m_StaminaMax + 400.0f : now.m_StaminaMax;
        reinterpret_cast<void (*)(std::uintptr_t, int)>(base + 0xcc7150)(info, life);
        reinterpret_cast<void (*)(std::uintptr_t, float)>(base + 0xcc74d8)(info, stamina);
        reinterpret_cast<void (*)(std::uintptr_t, float)>(base + 0xcc7410)(info, stamina);
        RefreshMeters(base);
        Logging.Log("[botw-coop] test : leven %d van %d kwart, stamina %.0f van %.0f", life, now.m_Hearts, static_cast<double>(stamina),
            static_cast<double>(now.m_StaminaMax));
    }
#endif

    bool DropTemporaryVitals() {
        const std::uintptr_t base = MainBase();
        const auto info = s_Offsets != nullptr ? PlayerInfo(base) : 0;
        if (info == 0)
            return false;
        /* Dezelfde drie functies waarmee het spel de kopieen bij het laden uit de vlaggen vult. */
        for (const std::uintptr_t fromFlag : { 0xcc7124ul, 0xcc744cul, 0xcc74b0ul })
            reinterpret_cast<void (*)(std::uintptr_t)>(base + fromFlag)(info);
        const Vitals now = ReadVitalsAt(info);
        int life = 0, maxLife = 0;
        std::uintptr_t lifePtr = 0;
        if (GetPlayerLife(life, maxLife, lifePtr) && life > now.m_Hearts && now.m_Hearts > 0)
            reinterpret_cast<void (*)(std::uintptr_t, int)>(base + 0xcc7150)(info, now.m_Hearts);
        reinterpret_cast<void (*)(std::uintptr_t, float)>(base + 0xcc74d8)(info, now.m_StaminaMax);
        RefreshMeters(base);
        return true;
    }

    bool AddInventoryItem(const char* name, int value, int& before, int& after, const WeaponBonus* bonus) {
        /*
         * uking::ui::PauseMenuDataMgr::itemGet(this, const SafeString& nom, int nombre, const WeaponModifierInfo*)
         * a main+0xd921bc (pour une arme, nombre = durabilite) ; instance : **(main+0x1d67af0) ; compte
         * de la liste des objets a +0x68+0x10. D'apres botw-coop (reverse-engineering.md, offsets.hpp ;
         * reecrit) ; reverifie sur notre image 1.9.0 (prologue, 8 appelants ; emplacement lu par 88
         * sites) et en jeu (essais gv1, vi1 : objets ajoutes, NOTES 5.34). Fil du jeu.
         */
        constexpr std::uintptr_t ItemGet = 0xd921bc;
        constexpr std::uintptr_t SafeStringVtableSlot = 0x1d66260;
        before = after = -1;
        if (s_Offsets == nullptr || name == nullptr || name[0] == '\0')
            return false;
        const std::uintptr_t base = MainBase();
        const auto mgr = PauseMenuDataMgr();
        const auto vtSlot = Peek<std::uintptr_t>(base + SafeStringVtableSlot);
        if (mgr == 0 || vtSlot == 0)
            return false;
        struct SafeString {
            std::uintptr_t m_Vtable;
            const char* m_Str;
        } str { vtSlot + 0x10, name };
        before = Peek<std::int32_t>(mgr + ItemListCount);
        /* WeaponModifierInfo : { u32 bits ; s32 valeur } (d'apres botw-coop, reverse-engineering.md). */
        const WeaponBonus* mod = bonus != nullptr && bonus->m_Flags != 0 ? bonus : nullptr;
        reinterpret_cast<void (*)(std::uintptr_t, const SafeString&, int, const void*)>(base + ItemGet)(mgr, str, value, mod);
        after = Peek<std::int32_t>(mgr + ItemListCount);
        return true;
    }

    bool GetPlayerLife(int& life, int& maxLife, std::uintptr_t& lifePtr) {
        /* Memes fonctions virtuelles que GetEnemyLife (cases 30 et 87), appliquees a l'acteur du
           joueur ; resultat a controler en jeu (NOTES 5.32). */
        PlayerState st;
        if (!ReadPlayer(st) || st.m_PlayerActor == 0 || !CanRead(st.m_PlayerActor, 0x850))
            return false;
        const auto actor = st.m_PlayerActor;
        const auto& info = exl::util::GetMainModuleInfo();
        const auto inMain = [&](std::uintptr_t p) {
            return p >= info.m_Total.m_Start && p < info.m_Total.m_Start + info.m_Total.m_Size;
        };
        const auto vtable = Peek<std::uintptr_t>(actor);
        if (!inMain(vtable) || !CanRead(vtable, 88 * 8))
            return false;
        const auto fnMax = Peek<std::uintptr_t>(vtable + 30 * 8);
        const auto fnLife = Peek<std::uintptr_t>(vtable + 87 * 8);
        if (!inMain(fnMax) || !inMain(fnLife))
            return false;
        lifePtr = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(fnLife)(actor);
        if (lifePtr < actor || lifePtr >= actor + 0x4000 || !CanRead(lifePtr, 4))
            return false;
        maxLife = reinterpret_cast<int (*)(std::uintptr_t)>(fnMax)(actor);
        life = Peek<std::int32_t>(lifePtr);
        return maxLife > 0 && maxLife <= 200 && life >= 0 && life <= maxLife + 120; /* + cœurs jaunes */
    }

    void LogEnemyLife(float radius) {
        PlayerState st;
        if (!ReadPlayer(st) || st.m_PlayerActor == 0 || s_ActorNameOffset == 0)
            return;
        const auto& info = exl::util::GetMainModuleInfo();
        const auto inMain = [&](std::uintptr_t p) {
            return p >= info.m_Total.m_Start && p < info.m_Total.m_Start + info.m_Total.m_Size;
        };
        int shown = 0;
        ForEachActor([&](std::uintptr_t actor) {
            const char* name = reinterpret_cast<const char*>(actor + s_ActorNameOffset);
            if (std::strncmp(name, "Enemy_", 6) != 0 || shown >= 12)
                return false;
            float p[3];
            GetActorPos(actor, p);
            const float dx = p[0] - st.m_Pos[0], dy = p[1] - st.m_Pos[1], dz = p[2] - st.m_Pos[2];
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d > radius)
                return false;
            shown++;
            const int state = Peek<std::uint8_t>(actor + 0x64);
            const auto vtable = Peek<std::uintptr_t>(actor);
            if (!inMain(vtable) || !CanRead(vtable, 88 * 8)) {
                Logging.Log("[botw-coop] leven : %s vtable buiten het programma (%lx)", name, vtable);
                return false;
            }
            const auto fnMax = Peek<std::uintptr_t>(vtable + 30 * 8);
            const auto fnLife = Peek<std::uintptr_t>(vtable + 87 * 8);
            if (!inMain(fnMax) || !inMain(fnLife) || state != 1) {
                Logging.Log("[botw-coop] leven : %-28s hash=%08x status=%d afst=%.1f : geen aanroep (functies %lx %lx)",
                    name, Peek<std::uint32_t>(actor + 0x640), state, static_cast<double>(d),
                    fnMax - info.m_Total.m_Start, fnLife - info.m_Total.m_Start);
                return false;
            }
            const auto lifePtr = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(fnLife)(actor);
            const int maxLife = reinterpret_cast<int (*)(std::uintptr_t)>(fnMax)(actor);
            int life = -9999;
            if (lifePtr != 0 && CanRead(lifePtr, 4))
                life = Peek<std::int32_t>(lifePtr);
            Logging.Log("[botw-coop] leven : %-28s hash=%08x afst=%.1f leven=%d max=%d (acteurpointer+0x%lx, functies main+0x%lx / +0x%lx)",
                name, Peek<std::uint32_t>(actor + 0x640), static_cast<double>(d), life, maxLife,
                lifePtr - actor, fnLife - info.m_Total.m_Start, fnMax - info.m_Total.m_Start);
            return false;
        });
        Logging.Log("[botw-coop] leven : %d vijand(en) binnen %.0f m", shown, static_cast<double>(radius));
    }

    int DropNearestEnemy(float height, float ahead) {
        PlayerState st;
        if (!ReadPlayer(st) || st.m_PlayerActor == 0 || s_ActorNameOffset == 0)
            return -10;
        std::uintptr_t best = 0;
        float bestD2 = 1.0e12f;
        ForEachActor([&](std::uintptr_t actor) {
            const char* name = reinterpret_cast<const char*>(actor + s_ActorNameOffset);
            /* COOP_TEST_ANY_ENEMY : tout ennemi (essais hors du plateau : Moblin, Lezalfos...). */
#ifdef COOP_TEST_ANY_ENEMY
            constexpr const char* Prefix = "Enemy_";
#else
            constexpr const char* Prefix = "Enemy_Bokoblin";
#endif
            if (std::strncmp(name, Prefix, std::strlen(Prefix)) != 0 || Peek<std::uint32_t>(actor + 0x640) == 0)
                return false;
            float p[3];
            GetActorPos(actor, p);
            const float dx = p[0] - st.m_Pos[0], dy = p[1] - st.m_Pos[1], dz = p[2] - st.m_Pos[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < bestD2) {
                bestD2 = d2;
                best = actor;
            }
            return false;
        });
        if (best == 0) {
            Logging.Log("[botw-coop] test val : geen op de kaart geplaatste Enemy_Bokoblin* in de lijst");
            return -11;
        }
        float mtx[12];
        GetActorMtx(best, mtx);
        const float from[3] = { mtx[3], mtx[7], mtx[11] };
        mtx[3] = st.m_Pos[0];
        mtx[7] = st.m_Pos[1] + height;
        mtx[11] = st.m_Pos[2] + ahead;
        const int rc = SetActorCharacterPos(best, mtx, true);
        s_DropActor = best;
        std::memcpy(s_DropMtx, mtx, sizeof(s_DropMtx));
        s_DropFrames = 20;
        Logging.Log("[botw-coop] test val : %s hash=%08x status=%d verplaatst van (%.2f, %.2f, %.2f) naar (%.2f, %.2f, %.2f), personagecontroller rc=%d",
            reinterpret_cast<const char*>(best + s_ActorNameOffset), Peek<std::uint32_t>(best + 0x640), Peek<std::uint8_t>(best + 0x64),
            static_cast<double>(from[0]), static_cast<double>(from[1]), static_cast<double>(from[2]),
            static_cast<double>(mtx[3]), static_cast<double>(mtx[7]), static_cast<double>(mtx[11]), rc);
        return rc;
    }

    std::uintptr_t GetActorASList(std::uintptr_t actor) {
        if (actor == 0)
            return 0;
        const auto list = Peek<std::uintptr_t>(actor + 0x560);
        return LooksLikeHeapPtr(list) ? list : 0;
    }

    bool NearestBokoblinPos(float out[3]) {
        PlayerState st;
        if (!ReadPlayer(st) || st.m_PlayerActor == 0 || s_ActorNameOffset == 0)
            return false;
        float bestD2 = 1.0e12f;
        bool found = false;
        ForEachActor([&](std::uintptr_t actor) {
            const char* name = reinterpret_cast<const char*>(actor + s_ActorNameOffset);
            /* Actif seulement (etat 1, +0x64) : un ennemi deja vaincu reste dans la liste a l'etat 0. */
            /* COOP_TEST_ANY_ENEMY : tout ennemi (essais hors du plateau : Moblin, Lezalfos...). */
#ifdef COOP_TEST_ANY_ENEMY
            constexpr const char* Prefix = "Enemy_";
#else
            constexpr const char* Prefix = "Enemy_Bokoblin";
#endif
            if (std::strncmp(name, Prefix, std::strlen(Prefix)) != 0 || Peek<std::uint32_t>(actor + 0x640) == 0
                || Peek<std::uint8_t>(actor + 0x64) != 1)
                return false;
            float p[3];
            GetActorPos(actor, p);
            const float dx = p[0] - st.m_Pos[0], dy = p[1] - st.m_Pos[1], dz = p[2] - st.m_Pos[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < bestD2) {
                bestD2 = d2;
                std::memcpy(out, p, sizeof(p));
                found = true;
            }
            return false;
        });
        return found;
    }

    const char* GetActorName(std::uintptr_t actor) {
        if (s_ActorNameOffset == 0 || actor == 0)
            return "";
        return reinterpret_cast<const char*>(actor + s_ActorNameOffset);
    }

#ifdef COOP_TEST_HIT_TRACE
    int CountHits(std::uintptr_t actor) {
        constexpr std::uintptr_t GetDamageCount = 0xc38a90;
        return reinterpret_cast<int (*)(std::uintptr_t)>(MainBase() + GetDamageCount)(actor);
    }

    void ReadHitSource(std::uintptr_t actor, int index, HitSource& out) {
        /* Het record wordt gevuld in main+0xc37fd8 : +0xe8 = wat raakt, +0xd8 = de acteur waar dat bij hoort (dezelfde als
           er geen andere is). Een koppeling lezen zoals main+0x120bc60 : openen (main+0x56d8d8), acteur op +8, sluiten
           (main+0x1126464). */
        constexpr std::uintptr_t GetDamage = 0xc389b0, OpenLink = 0x56d8d8, CloseLink = 0x1126464;
        const auto base = MainBase();
        const auto damage = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t, int)>(base + GetDamage)(actor, index);
        if (damage == 0)
            return;
        const auto read = [&](std::uintptr_t link, char (&name)[48], std::uintptr_t& linked) {
            struct Access {
                std::uint8_t m_Held = 0;
                std::uintptr_t m_Actor = 0;
                std::uint8_t m_Other = 0;
            } access;
            reinterpret_cast<bool (*)(std::uintptr_t, Access*)>(base + OpenLink)(link, &access);
            linked = access.m_Actor;
            if (linked != 0)
                std::snprintf(name, sizeof(name), "%s", GetActorName(linked));
            reinterpret_cast<void (*)(Access*)>(base + CloseLink)(&access);
        };
        read(damage + 0xe8, out.m_Name, out.m_Actor);
        read(damage + 0xd8, out.m_OwnerName, out.m_Owner);
    }
#endif

    std::uintptr_t ReadLinkedActor(std::uintptr_t link) {
        /* Zoals main+0xb8e084 : openen (main+0x56d8d8), acteur op +8, sluiten (main+0x1126464). */
        struct Access {
            std::uint8_t   m_Held = 0;
            std::uintptr_t m_Actor = 0;
            std::uint8_t   m_Other = 0;
        } access;
        reinterpret_cast<bool (*)(std::uintptr_t, Access*)>(MainBase() + 0x56d8d8)(link, &access);
        const auto actor = access.m_Actor;
        reinterpret_cast<void (*)(Access*)>(MainBase() + 0x1126464)(&access);
        return actor;
    }

    void HideModel(std::uintptr_t actor) {
        const auto models = actor != 0 ? Peek<std::uintptr_t>(actor + 0x4e0) : 0;
        if (!LooksLikeHeapPtr(models) || Peek<int>(models + 0x38) <= 0)
            return;
        const auto list = Peek<std::uintptr_t>(models + 0x40);
        const auto holder = LooksLikeHeapPtr(list) ? Peek<std::uintptr_t>(list) : 0;
        if (LooksLikeHeapPtr(holder))
            *reinterpret_cast<std::uint8_t*>(holder + 30) &= static_cast<std::uint8_t>(~0x20u);
    }

    std::uintptr_t ModelsOf(std::uintptr_t actor) {
        const auto models = s_Offsets != nullptr && actor != 0 ? Peek<std::uintptr_t>(actor + 0x4e0) : 0;
        const auto list = LooksLikeHeapPtr(models) ? Peek<std::uintptr_t>(models + 0x40) : 0;
        const int n = LooksLikeHeapPtr(list) ? Peek<int>(models + 0x38) : 0;
        if (n <= 0 || n > 64)
            return 0;
        for (int i = 0; i < n; i++) { /* ShowSkin leest van elk deel het bestand (+0xe0) zonder te kijken of het er is */
            const auto holder = Peek<std::uintptr_t>(list + i * 8);
            const auto unit = LooksLikeHeapPtr(holder) ? Peek<std::uintptr_t>(holder) : 0;
            if (!LooksLikeHeapPtr(unit) || Peek<std::uintptr_t>(unit + 0xe0) == 0)
                return 0;
        }
        return models;
    }

    void ShowSkin(std::uintptr_t body, std::uintptr_t piece, bool visible) {
        /* main+0x126ba4c (beheer, niet gebruikt ; modellen van Link ; modellen van het stuk of 0 = alles ; tonen) : elk materiaal van
           Link met een groep (HideMaterialGroup) die het stuk ook noemt, gaat aan of uit. Zo doet main+0x1175324 het bij Link zelf. */
        constexpr std::uintptr_t SetGroups = 0x126ba4c;
        if (body != 0)
            reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, bool)>(MainBase() + SetGroups)(0, body, piece, visible);
    }

    bool ReadBone(std::uintptr_t actor, const char* name, Bone& bone, float rel[12]) {
        constexpr std::uintptr_t GotSafeStringVtable = 0x1d66260;
        if (s_Offsets == nullptr || actor == 0)
            return false;
        const auto models = Peek<std::uintptr_t>(actor + 0x4e0);
        if (!LooksLikeHeapPtr(models) || Peek<int>(models + 0x38) <= 0)
            return false;
        const auto list = Peek<std::uintptr_t>(models + 0x40);
        const auto holder = LooksLikeHeapPtr(list) ? Peek<std::uintptr_t>(list) : 0;
        const auto unit = LooksLikeHeapPtr(holder) ? Peek<std::uintptr_t>(holder) : 0;
        if (!LooksLikeHeapPtr(unit))
            return false;
        const auto vtable = Peek<std::uintptr_t>(unit);
        const auto inMain = [](std::uintptr_t p) { return p >= MainBase() && p < MainBase() + 0x1f00000; };
        if (!inMain(vtable))
            return false;
        if (bone.m_Models != models || bone.m_Unit != unit || bone.m_Name != name) {
            const auto find = Peek<std::uintptr_t>(vtable + 0x38);
            const auto stringVtable = Peek<std::uintptr_t>(MainBase() + GotSafeStringVtable);
            if (!inMain(find) || stringVtable == 0)
                return false;
            struct SafeString {
                std::uintptr_t m_Vtable;
                const char* m_Str;
            } str { stringVtable + 0x10, name };
            bone.m_Index = reinterpret_cast<int (*)(std::uintptr_t, const SafeString*)>(find)(unit, &str);
            bone.m_Models = models;
            bone.m_Unit = unit;
            bone.m_Name = name;
        }
        const auto read = Peek<std::uintptr_t>(vtable + 0x70);
        if (bone.m_Index < 0 || !inMain(read))
            return false;
        alignas(16) float world[12] = {};
        reinterpret_cast<void (*)(std::uintptr_t, float*, int)>(read)(unit, world, bone.m_Index);
        const float* a = reinterpret_cast<const float*>(models + 0x58);
        const float t[3] = { world[3] - a[3], world[7] - a[7], world[11] - a[11] };
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++)
                rel[r * 4 + c] = a[r] * world[c] + a[4 + r] * world[4 + c] + a[8 + r] * world[8 + c];
            rel[r * 4 + 3] = a[r] * t[0] + a[4 + r] * t[1] + a[8 + r] * t[2];
        }
        for (int i = 0; i < 12; i++)
            if (!(rel[i] > -5.0f && rel[i] < 5.0f)) /* ook NaN */
                return false;
        return true;
    }

    bool PlayActorSequence(std::uintptr_t actor, const char* name, int slot) {
        /*
         * BOTW 1.9.0 seulement (adresses citees par botw-coop, docs/reverse-engineering.md et
         * offsets.hpp, et reverifiees sur notre image de main 1.9.0, NOTES 5.27) :
         * - Actor+0x560 : ksys::as::ASList* (meme decalage que la decompilation 1.5.0) ;
         * - main+0x149f24c : (ASList*, f32, f32, const sead::SafeString& nom, int creneau, int banque, bool),
         *   qui ne fait rien si l'acteur (+0xd8) manque, si creneau >= +0xb8, si banque >= creneau+0x20,
         *   ou si le nom n'est pas trouve (recherche par dichotomie, main+0x149ed3c -> main+0x14ffdb4) ;
         * - sead::SafeString : { vtable, const char* } ; vtable = *(main+0x1d66260) + 0x10, chargee
         *   ainsi par la fonction elle-meme (main+0x149f2bc).
         * Arguments (-1, -1, ..., 0, 0, vrai) : ceux de botw-coop (PlayAS).
         */
        constexpr std::uintptr_t Actor_ASList = 0x560;
        constexpr std::uintptr_t StartSequence = 0x149f24c;
        constexpr std::uintptr_t GotSafeStringVtable = 0x1d66260;
        if (s_Offsets == nullptr || actor == 0 || name == nullptr || slot < 0)
            return false;
        const auto list = Peek<std::uintptr_t>(actor + Actor_ASList);
        const auto vtableSlot = Peek<std::uintptr_t>(MainBase() + GotSafeStringVtable);
        if (!LooksLikeHeapPtr(list) || vtableSlot == 0)
            return false;
        struct SafeString {
            std::uintptr_t m_Vtable;
            const char* m_Str;
        } str { vtableSlot + 0x10, name };
        /* Eerste float < 0 : main+0x14bb230 neemt de Morph (overvloeien) van het AS-bestand (build_puppet.py) ; mengen
           doet het alleen als bit 2 van ASList+0x163 staat, en dat staat bij de pop (nagekeken 21-12-2026). */
        using StartFn = void (*)(std::uintptr_t, float, float, const SafeString*, int, int, bool);
        /* Creneau : la fonction du jeu ne fait rien s'il depasse le nombre de creneaux de la liste (+0xb8). */
        reinterpret_cast<StartFn>(MainBase() + StartSequence)(list, -1.0f, -1.0f, &str, slot, 0, true);
        return true;
    }

    void LogNearbyActors(float radius, float farRadius) {
        PlayerState st;
        if (!ReadPlayer(st) || st.m_PlayerActor == 0 || s_ActorNameOffset == 0)
            return;

        const auto creator = Peek<std::uintptr_t>(MainBase() + s_Offsets->m_ActorCreatorInstancePtr);
        if (!LooksLikeHeapPtr(creator))
            return;

        /*
         * ActorCreator::mActorList (decomp actActorCreator.h) : sead::OffsetList<Actor>
         * place apres vtable, disposer (0x20) et deux pointeurs de tas, donc a +0x38.
         * sead::ListImpl : noeud sentinelle {prev, next}, nombre, decalage du noeud dans l'objet.
         */
        constexpr std::size_t Creator_ActorList = 0x38;
        const auto sentinel = creator + Creator_ActorList;
        const auto count = Peek<std::int32_t>(sentinel + 0x10);
        const auto nodeOffset = Peek<std::int32_t>(sentinel + 0x14);
        Logging.Log("[botw-coop] acteurs : ActorCreator-lijst, %d acteur(s), knooppuntverschuiving 0x%x", count, nodeOffset);
        if (count <= 0 || count > 20000 || nodeOffset < 0 || nodeOffset > 0x2000)
            return;

        int shown = 0;
        auto node = Peek<std::uintptr_t>(sentinel + 0x8); /* next */
        for (int i = 0; i < count && i < 20000 && node != sentinel && LooksLikeHeapPtr(node); i++) {
            const auto actor = node - static_cast<std::uintptr_t>(nodeOffset);
            float pos[3];
            GetActorPos(actor, pos);
            const float dx = pos[0] - st.m_Pos[0];
            const float dy = pos[1] - st.m_Pos[1];
            const float dz = pos[2] - st.m_Pos[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            char name[48] = {};
            std::memcpy(name, reinterpret_cast<const void*>(actor + s_ActorNameOffset), sizeof(name) - 1);
            /* Au-dela du rayon, seulement les ennemis et les coffres (pour les reperer de loin). */
            const bool farInteresting = d2 <= farRadius * farRadius
                && (std::strncmp(name, "Enemy_", 6) == 0 || std::strncmp(name, "TBox_", 5) == 0);
            if ((d2 <= radius * radius || farInteresting) && shown < 200) {
                /* Actor::mHashId (+0x640 en 1.5.0, actActor.h) : identifiant de l'objet de carte, 0 si cree en jeu. */
                Logging.Log("[botw-coop] acteur : %-40s hash=%08x status=%d pos=(%.2f, %.2f, %.2f) afst=%.1f",
                    name, Peek<std::uint32_t>(actor + 0x640), Peek<std::uint8_t>(actor + 0x64), static_cast<double>(pos[0]), static_cast<double>(pos[1]), static_cast<double>(pos[2]),
                    static_cast<double>(std::sqrt(d2)));
                shown++;
            }
            node = Peek<std::uintptr_t>(node + 0x8);
        }
        Logging.Log("[botw-coop] acteurs : %d getoond binnen een straal van %.0f m", shown, static_cast<double>(radius));
    }

    namespace {
        /* Cherche un code d'action d'attention (AttActionCode, 0x1800000..0x1800029, actAttention.h). */
        void ScanForActionCodes(const char* label, std::uintptr_t base, std::size_t size) {
            for (std::size_t off = 0; off + 4 <= size; off += 4) {
                const auto v = Peek<std::uint32_t>(base + off);
                if (v >= 0x1800000u && v <= 0x1800029u)
                    Logging.Log("[botw-coop] aandacht : %s +0x%lx = actiecode 0x%x", label, off, v);
            }
        }

        void DumpWords(const char* label, std::uintptr_t base, std::size_t size) {
            for (std::size_t off = 0; off + 0x20 <= size; off += 0x20) {
                Logging.Log("[botw-coop] aandacht : %s +0x%03lx : %016lx %016lx %016lx %016lx", label, off,
                    Peek<std::uint64_t>(base + off), Peek<std::uint64_t>(base + off + 8),
                    Peek<std::uint64_t>(base + off + 0x10), Peek<std::uint64_t>(base + off + 0x18));
            }
        }
    }

    void LogAttention(std::uintptr_t actor) {
        constexpr std::size_t Actor_Attention = 0x5d8; /* Actor::mAttention (actActor.h, 1.5.0) */
        const auto att = Peek<std::uintptr_t>(actor + Actor_Attention);
        const auto main0 = MainBase();
        Logging.Log("[botw-coop] aandacht : acteur=%lx mAttention=%lx (main=%lx)", actor, att, main0);
        if (!LooksLikeHeapPtr(att) || !IsReadable(att, 0x200))
            return;
        DumpWords("objet", att, 0x200);
        ScanForActionCodes("objet", att, 0x200);
        {
            /* Entrees (mesure a1) : nombre a +0x10, tableau a +0x18, 0x68 octets par entree,
               entree+0x8 = res::AttClientList::Client*, Client+0xa0 = res::AttClient*
               (resResourceAttClient.h), AttClient : mAttType a 0x2b0, mActionCode a 0x2b4
               (apres ParamIO 0x278 et Resource 0x38). */
            const auto n = Peek<std::int32_t>(att + 0x10);
            const auto buf = Peek<std::uintptr_t>(att + 0x18);
            for (int i = 0; i < n && i < 8 && LooksLikeHeapPtr(buf) && IsReadable(buf + i * 0x68, 0x68); i++) {
                const auto e = buf + i * 0x68;
                const auto client = Peek<std::uintptr_t>(e + 0x8);
                std::uintptr_t res = 0;
                std::uint32_t type = 0xffffffff, code = 0xffffffff, prio = 0xffffffff;
                if (LooksLikeHeapPtr(client) && IsReadable(client, 0xa8)) {
                    res = Peek<std::uintptr_t>(client + 0xa0);
                    if (LooksLikeHeapPtr(res) && IsReadable(res, 0x2c0)) {
                        type = Peek<std::uint32_t>(res + 0x2b0);
                        code = Peek<std::uint32_t>(res + 0x2b4);
                        prio = Peek<std::uint32_t>(res + 0x2b8);
                    }
                }
                Logging.Log("[botw-coop] aandacht : item %d op %lx : client=%lx bron=%lx type=%u code=0x%x prioriteit=%u | +0x10=%d +0x60=%08x",
                    i, e, client, res, type, code, prio, Peek<std::int32_t>(e + 0x10), Peek<std::uint32_t>(e + 0x60));
            }
        }
        char label[64];
        for (std::size_t off = 0; off < 0x200; off += 8) {
            const auto p = Peek<std::uintptr_t>(att + off);
            if (!LooksLikeHeapPtr(p) || p == actor || (p >= att && p < att + 0x200) || !IsReadable(p, 0x200))
                continue;
            /* Les pointeurs dans le module main (vtables) ne nous interessent pas ici. */
            if (p >= main0 && p < main0 + exl::util::GetMainModuleInfo().m_Total.m_Size)
                continue;
            std::snprintf(label, sizeof(label), "*(objet+0x%lx)=%lx", off, p);
            ScanForActionCodes(label, p, 0x200);
            for (std::size_t o2 = 0; o2 < 0x200; o2 += 8) {
                const auto q = Peek<std::uintptr_t>(p + o2);
                if (!LooksLikeHeapPtr(q) || q == actor || q == att || !IsReadable(q, 0x200))
                    continue;
                if (q >= main0 && q < main0 + exl::util::GetMainModuleInfo().m_Total.m_Size)
                    continue;
                std::snprintf(label, sizeof(label), "*(*(objet+0x%lx)+0x%lx)=%lx", off, o2, q);
                ScanForActionCodes(label, q, 0x200);
            }
        }
        Logging.Log("[botw-coop] aandacht : einde");
    }

    /*
     * Actor::mAttention (+0x5d8, actActor.h) n'est pas decompile. Mesure sur
     * Npc_Kakariko003 (essais a1/a2, NOTES 5.7) : nombre d'entrees a +0x10, tableau a
     * +0x18, une entree de 0x68 octets par interaction (Parler, verrouillage...).
     * Mettre le nombre a 0 retire l'invite « Parler » et le marqueur ; le jeu ne le
     * retablit pas et detruit l'acteur sans erreur ensuite (essai a2, Game Over).
     */
    int DisableActorAttention(std::uintptr_t actor) {
        const auto att = Peek<std::uintptr_t>(actor + 0x5d8);
        if (!LooksLikeHeapPtr(att) || !CanRead(att, 0x20))
            return -1;
        const auto n = Peek<std::int32_t>(att + 0x10);
        if (n < 0 || n > 16)
            return -2;
        /* Controle de forme : le tableau suit l'objet lui-meme (mesure : objet + 0x68). */
        const auto buf = Peek<std::uintptr_t>(att + 0x18);
        if (n > 0 && (buf < att || buf > att + 0x400))
            return -3;
        if (n > 0) {
            const std::int32_t zero = 0;
            std::memcpy(reinterpret_cast<void*>(att + 0x10), &zero, sizeof(zero));
        }
        return n;
    }

    void LogPlayerActorLayout() {
        PlayerState st;
        if (!ReadPlayer(st) || st.m_PlayerActor == 0)
            return;

        const auto actor = st.m_PlayerActor;
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(actor);

        /* Nom : la chaine "GameROMPlayer" stockee dans l'objet (tampon de mName). */
        static const char playerName[] = "GameROMPlayer";
        for (std::size_t off = 8; off < 0x180; off++) {
            if (std::memcmp(bytes + off, playerName, sizeof(playerName)) == 0) {
                s_ActorNameOffset = off;
                Logging.Log("[botw-coop] spelersacteur : naam \"%s\" gevonden op +0x%lx", playerName, off);
                break;
            }
        }
        if (s_ActorNameOffset == 0)
            Logging.Log("[botw-coop] spelersacteur : naam niet gevonden in de eerste 0x180 bytes");

        /* Position : trois floats espaces de 0x10 (colonne de translation d'une Matrix34f). */
        int found = 0;
        for (std::size_t off = 0x100; off + 0x30 <= 0x900 && found < 6; off += 4) {
            float x, y, z;
            std::memcpy(&x, bytes + off + 0x0c, 4);
            std::memcpy(&y, bytes + off + 0x1c, 4);
            std::memcpy(&z, bytes + off + 0x2c, 4);
            const auto close = [](float a, float b) { const float d = a - b; return d > -0.5f && d < 0.5f; };
            if (close(x, st.m_Pos[0]) && close(y, st.m_Pos[1]) && close(z, st.m_Pos[2])) {
                found++;
                Logging.Log("[botw-coop] spelersacteur : matrix met de spelerspositie op +0x%lx%s",
                    off, off == Actor_Mtx ? " (= verwachte verschuiving van mMtx)" : "");
            }
        }
        if (found == 0)
            Logging.Log("[botw-coop] spelersacteur : geen enkele matrix bevat de positie (mMtx-verschuiving niet bevestigd)");
    }

    /* ---- Gebeurtenissen ---- */

    namespace {
        /* BOTW 1.9.0, gemeten voor cutscene.cpp (NOTES 5.58, functie main+0x1425c5c, TimeMgr::callBloodMoonDemo). */
        constexpr std::uintptr_t EvtManagerInstance = 0x1e3a638;
        constexpr std::uintptr_t EvtMetadataCtor = 0x11126b8;  /* evt::Metadata(this, event, entry, type) */
        constexpr std::uintptr_t EvtCallEvent = 0x110d500;     /* evt::Manager::callEvent(mgr, &meta, actor, x) */
        constexpr std::uintptr_t EvtMetadataDtor = 0x11128b4;
        constexpr std::size_t EvtMetadataSize = 0x180;         /* gereserveerd zoals de functie van het spel */
    }

    bool CallEvent(const char* flow, const char* entry) {
        if (s_Offsets == nullptr || flow == nullptr || flow[0] == '\0')
            return false;
        const auto base = MainBase();
        if (!CanReadMemory(base + EvtManagerInstance, 8))
            return false;
        const auto mgr = *reinterpret_cast<const std::uintptr_t*>(base + EvtManagerInstance);
        if (mgr == 0)
            return false;
        alignas(16) static std::uint8_t meta[EvtMetadataSize];
        std::memset(meta, 0, sizeof(meta));
        using Ctor = void (*)(void*, const char*, const char*, const char*);
        using Call = bool (*)(std::uintptr_t, void*, std::uintptr_t, std::uintptr_t);
        using Dtor = void (*)(void*);
        reinterpret_cast<Ctor>(base + EvtMetadataCtor)(meta, flow, entry != nullptr && entry[0] != '\0' ? entry : flow, "");
        const bool ok = reinterpret_cast<Call>(base + EvtCallEvent)(mgr, meta, 0, 0);
        reinterpret_cast<Dtor>(base + EvtMetadataDtor)(meta);
        return ok;
    }

    bool WallBetween(const float from[3], const float to[3]) {
        /* bool (const Vec3* van, const Vec3* naar, Vec3* raakpunt, Vec3* normaal, void*, float omhoog) : lagen EntityGround (8..10),
           EntityGroundObject (2) en EntityTree (12), met een eigen leesslot op de wereld van de natuurkunde (main+0x13055dc). */
        using RayFn = bool (*)(const float*, const float*, float*, float*, void*, float);
        return IsSupported() && reinterpret_cast<RayFn>(MainBase() + 0xbd78a0)(from, to, nullptr, nullptr, nullptr, 0.0f);
    }

    std::uint32_t LastRiddenHorseId() {
        /* Paardenbeheerder (1.9.0) : wijzer op main+0x1e3c870, koppeling op +0x30 (volgnummer op +0x38, -1 = leeg). Het spel zet hem bij
           het opstappen (main+0x11c24bc) en als het het paard uit de save neerzet (main+0x11be600). Alleen lezen. */
        if (!IsSupported())
            return 0;
        const auto manager = Peek<std::uintptr_t>(MainBase() + 0x1e3c870);
        if (!LooksLikeHeapPtr(manager) || !CanRead(manager, 0x40))
            return 0;
        const auto id = Peek<std::uint32_t>(manager + 0x38);
        return id != 0xffffffffu ? id : 0;
    }

    bool ContentFileExists(const char* path) {
        /* nn::fs, door het spel zelf geimporteerd (zie config.cpp). */
        struct FileHandle {
            void* m_Handle;
        };
        using OpenFn = std::uint32_t (*)(FileHandle* out, const char* path, int mode);
        using CloseFn = void (*)(FileHandle handle);
        /* Geen static met berekende beginwaarde : die liet het spel vastlopen (gear.cpp, NOTES 5.50). Zelden opgeroepen. */
        const std::uintptr_t open = coop::dynsym::Find("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci");
        const std::uintptr_t close = coop::dynsym::Find("_ZN2nn2fs9CloseFileENS0_10FileHandleE");
        if (open == 0 || close == 0 || path == nullptr)
            return false;
        FileHandle file {};
        if (reinterpret_cast<OpenFn>(open)(&file, path, 1 /* OpenMode_Read */) != 0)
            return false;
        reinterpret_cast<CloseFn>(close)(file);
        return true;
    }

}
