#include "anim_state.hpp"

#include "champion_fx.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "enemy_life.hpp"
#include "game.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <bit>
#include <cstring>

namespace coop::anim_state {

    namespace {

        /* Adresses 1.9.0 : voir game::PlayActorSequence (reverifiees sur notre image de main, NOTES 5.27). */
        constexpr std::uintptr_t StartSequence = 0x149f24c;
        constexpr std::uintptr_t Actor_ASList = 0x560;

        struct SafeString {
            std::uintptr_t m_Vtable;
            const char* m_Str;
        };

        std::atomic<std::uintptr_t> s_PlayerList { 0 };
        std::atomic<std::uint8_t> s_Local { Ground };
        std::atomic<std::uint32_t> s_Seen { 0 };

        /* Sequence surveillee : compteur pair au repos, impair pendant l'ecriture (lecteurs sans verrou). */
        std::atomic<std::uintptr_t> s_WatchList { 0 };
        std::atomic<std::uint32_t> s_WatchSeq { 0 };
        std::atomic<std::uint32_t> s_WatchCount { 0 };
        char s_WatchName[48] = {};
        std::atomic_flag s_WatchLock = ATOMIC_FLAG_INIT;
        /* Images du jeu (OnFrame) et image du debut de la derniere sequence surveillee. */
        std::atomic<std::uint32_t> s_Frames { 0 };
        std::atomic<std::uint32_t> s_WatchFrame { 0 };

        void RecordWatched(const char* name) {
            if (s_WatchLock.test_and_set(std::memory_order_acquire))
                return; /* autre fil en train d'ecrire : la sequence suivante passera */
            s_WatchSeq.fetch_add(1, std::memory_order_acq_rel);
            s_WatchFrame.store(s_Frames.load(std::memory_order_relaxed), std::memory_order_relaxed);
            std::size_t i = 0;
            for (; i < sizeof(s_WatchName) - 1 && name[i] != '\0'; i++)
                s_WatchName[i] = name[i];
            s_WatchName[i] = '\0';
            s_WatchCount.fetch_add(1, std::memory_order_relaxed);
            s_WatchSeq.fetch_add(1, std::memory_order_release);
            s_WatchLock.clear(std::memory_order_release);
        }

        bool StartsWith(const char* s, const char* prefix) {
            return std::strncmp(s, prefix, std::strlen(prefix)) == 0;
        }

        /* Points faibles de la Bete du Fleau (ASList GanonBeast : WeakPoint00On..WeakPoint11Off, WeakPointLastOn/Off,
           tous hors du creneau 0) : bit n allume par WeakPointNNOn, eteint par WeakPointNNOff ; bit 31 pour Last. */
        std::atomic<std::uint32_t> s_WeakMask { 0 };
        std::atomic<std::uint32_t> s_WeakEvents { 0 };

        void NoteWeakPoint(const char* name, int slot) {
            const char* rest = name + 9; /* apres « WeakPoint » */
            int bit = -1;
            if (StartsWith(rest, "Last"))
                bit = 31, rest += 4;
            else if (rest[0] >= '0' && rest[0] <= '9' && rest[1] >= '0' && rest[1] <= '9')
                bit = (rest[0] - '0') * 10 + (rest[1] - '0'), rest += 2;
            if (bit < 0 || bit > 31)
                return;
            const bool on = std::strcmp(rest, "On") == 0, off = std::strcmp(rest, "Off") == 0;
            if (!on && !off)
                return;
            const std::uint32_t mask = 1u << bit;
            const auto before = on ? s_WeakMask.fetch_or(mask, std::memory_order_relaxed)
                                   : s_WeakMask.fetch_and(~mask, std::memory_order_relaxed);
            s_WeakEvents.fetch_add(1, std::memory_order_relaxed);
            Logging.Log("[botw-coop] test : zwak punt \"%s\" (slot %d), masker %08x -> %08x", name, slot,
                before, on ? (before | mask) : (before & ~mask));
        }

        /* Classement d'une sequence du creneau 0 du joueur (noms de l'ASList « Player »). */
        std::uint8_t Classify(const char* n) {
            if (std::strcmp(n, "ClimbWait") == 0)
                return ClimbWait;
            if (StartsWith(n, "ClimbMove") || StartsWith(n, "ClimbJump") || StartsWith(n, "WallDash") || std::strcmp(n, "ClimbSlip") == 0)
                return Climb;
            if (std::strcmp(n, "SwimWait") == 0)
                return SwimWait;
            if (std::strcmp(n, "SwimDash") == 0)
                return SwimDash;
            if (StartsWith(n, "SwimMove") || std::strcmp(n, "SwimAtnMove") == 0)
                return Swim;
            if (std::strcmp(n, "ParashawlGlide") == 0 || std::strcmp(n, "SurfingOnPara") == 0)
                return Glide;
            if (std::strcmp(n, "Fall") == 0 || StartsWith(n, "SlippingDown"))
                return Fall;
            if (StartsWith(n, "Surfing"))
                return Surf;
            if (std::strcmp(n, "SquatWait") == 0 || std::strcmp(n, "SquatMove") == 0 || std::strcmp(n, "SquatAtnMove") == 0)
                return Sneak;
            if (std::strcmp(n, "Slide") == 0 || std::strcmp(n, "SlideBrake") == 0)
                return Slide;
            return Ground;
        }

        /*
         * Rijden (paard, motor) : een rit duurt lang zonder nieuwe reeks, dus de toestand blijft staan tot een reeks
         * die duidelijk "niet meer rijden" betekent. Namen uit de ASList Player (Player.baslist, 1.9.0) : de motor deelt
         * veel reeksen met het paard (JumpHorseRide, AimHorse*, Cut*HorseRide, RideonAboveHorse...) ; die houden de
         * toestand zoals hij is.
         */
        enum class Ride : std::uint8_t { None, Horse, Bike, Wheelie, Keep, Exit };

        Ride RideClass(const char* n) {
            if (std::strcmp(n, "MotorcycleWheelie") == 0)
                return Ride::Wheelie;
            if (StartsWith(n, "Motorcycle"))
                return Ride::Bike;
            if (StartsWith(n, "HorseRun") || std::strcmp(n, "HorseWait") == 0 || StartsWith(n, "Horse_")
                || std::strcmp(n, "RideonWaitHorse") == 0 || std::strcmp(n, "RideonRunHorse") == 0
                || std::strcmp(n, "RideonHorseJump") == 0)
                return Ride::Horse;
            /* Eraf geslagen (zonder DismountHorse) of gewoon te voet bezig ; namen uit de ASList « Player » van 1.9.0. */
            static constexpr const char* OnFoot[] = {
                "DamageL", "DamageLStand", "DamageM", "LandDamage", "LandDamageStand", "DeadRagdoll", "WaitAttention",
                "MoveAttention", "CutS1", "CutS2", "CutS3", "CutS4", "CutSF", "CutDash", "CutJumpSt", "BackJump", "Step", "FrontRoll",
            };
            for (const char* name : OnFoot)
                if (std::strcmp(n, name) == 0)
                    return Ride::Exit;
            if (std::strcmp(n, "DismountHorse") == 0 || std::strcmp(n, "Wait") == 0 || std::strcmp(n, "Move") == 0
                || std::strcmp(n, "Dash") == 0 || std::strcmp(n, "Land") == 0 || std::strcmp(n, "Jump") == 0
                || std::strcmp(n, "Fall") == 0 || std::strcmp(n, "Dead") == 0 || std::strcmp(n, "HorseDead") == 0)
                return Ride::Exit;
            return Ride::Keep;
        }

        std::atomic<std::uint8_t> s_Ride { Ground }; /* hook en OnFrame */

        /*
         * Actions : sequence du vrai joueur (ASList « Player ») -> sequence du pantin, et duree de tenue
         * (choix, d'apres la longueur approximative des clips ; pas une mesure). Code = indice + 1.
         */
        struct Action {
            const char* m_Player;
            const char* m_Puppet;
            int m_HoldMs;
        };
        constexpr Action Actions[] = {
            { "CutS1", "CutS1", 600 },       { "CutS2", "CutS2", 600 },       { "CutS3", "CutS3", 700 },
            { "CutSF", "CutSF", 900 },       { "CutDash", "CutDash", 800 },   { "CutFall", "CutFall", 900 },
            { "CutJumpSt", "CutJump", 900 }, { "BowCharge", "BowCharge", 2000 }, { "BowShoot", "BowShoot", 600 },
            { "Jump", "Jump", 700 },         { "GuardJust", "GuardJust", 600 },
            /* Codes 12..16 : geraakt, neergaan en opstaan (pantin : DamageS/M/L, Dead, GetUp ; build_puppet.py).
               DamageL eindigt liggend : blijft liggen tot het opstaan (DamageLStand) binnenkomt. */
            { "DamageS", "DamageS", 600 },   { "DamageM", "DamageM", 900 },   { "DamageL", "DamageL", 3000 },
            { "Dead", "Dead", 3000 },        { "DamageLStand", "GetUp", 1300 },
            /* Code 17 : klap op het schild (geen reeks van de speler : pvp.cpp zet hem zelf, ActGuardHit). */
            { "#GuardHit", "GuardHit", 500 },
            /* Codes 18..27 (21-12-2026, speltest : de opgeladen draaiaanval deed geen schade) : meer aanvallen uit de
               ASList Player van GameROMPlayer. Een ouder module kent deze codes niet en negeert ze. */
            { "CutCharge", "CutCharge", 1000 }, { "CutChargeF", "CutCharge", 1000 },
            { "CutChargeLswordSpin", "CutCharge", 1500 }, { "CutJustRush", "CutRush", 1300 },
            { "CutJustFinish", "CutSF", 900 },  { "CutAfterJust", "CutS2", 600 },
            { "CutS4", "CutS3", 700 },          { "CutNinja", "CutNinja", 800 },
            { "CutReverse", "CutS1", 600 },     { "CutAfterJump", "CutJump", 900 },
            /* 28, 29 : slagen te paard. */
            { "CutHorseRide", "CutS1", 700 },   { "CutJumpHorseRide", "CutJump", 900 },
            /* 30..32 (21-12-2026) : achterwaartse salto, zijsprong (Z-targeting) en rol. De richting van de stap kiest
               de ontvanger uit de beweging (remote_actor.cpp, StepNames). */
            { "BackJump", "BackJump", 800 },    { "Step", "StepL", 500 },     { "FrontRoll", "Roll", 600 },
            /* 33..36 : sprongen te paard (build_puppet.py) ; het paard van de partner springt mee (horse.cpp). */
            { "Horse_Jump_Gear_3", "HorseJump3", 1200 },   { "Horse_Jump_Gear_3_S", "HorseJump3S", 1070 },
            { "Horse_Jump_Gear_Top", "HorseJumpT", 1040 }, { "Horse_Jump_Gear_Top_S", "HorseJumpTS", 1000 },
        };
        constexpr int ActionCount = sizeof(Actions) / sizeof(Actions[0]);
        std::atomic<std::uint32_t> s_ActionLogs { 0 };
        std::atomic<std::uint32_t> s_GuardLogs { 0 };

        HOOK_DEFINE_TRAMPOLINE(StartSequenceHook) {
            static void Callback(std::uintptr_t list, float a, float b, const SafeString* name, int slot, int bank, bool flag) {
                /* Schild omhoog (ZL met schild) : het gezicht (sleuf 3) begint dan FaceShieldGuard. Met de partner
                   in de buurt gaat het gezicht daarna naar FaceBattle terwijl het schild omhoog blijft (speltest
                   21-12-2026) : omlaag pas als ZL los is (input_inject.cpp, ReleaseGuard). */
                if (slot == 3 && list != 0 && list == s_PlayerList.load(std::memory_order_relaxed) && name != nullptr
                    && name->m_Str != nullptr && std::strcmp(name->m_Str, "FaceShieldGuard") == 0
                    && !g_LocalGuard.exchange(true, std::memory_order_relaxed)
                    && s_GuardLogs.fetch_add(1, std::memory_order_relaxed) < 60)
                    Logging.Log("[botw-coop] lokale animatie : schild omhoog");
                if (slot == 0 && list != 0 && list == s_PlayerList.load(std::memory_order_relaxed) && name != nullptr
                    && name->m_Str != nullptr) {
                    char buf[48];
                    std::size_t i = 0;
                    for (; i < sizeof(buf) - 1 && name->m_Str[i] != '\0'; i++)
                        buf[i] = name->m_Str[i];
                    buf[i] = '\0';
                    for (int a = 0; a < ActionCount; a++)
                        if (std::strcmp(buf, Actions[a].m_Player) == 0) {
                            g_LocalAction.store(static_cast<std::uint8_t>(a + 1), std::memory_order_relaxed);
                            g_LocalActions.fetch_add(1, std::memory_order_release);
                            if (s_ActionLogs.fetch_add(1, std::memory_order_relaxed) < 40)
                                Logging.Log("[botw-coop] lokale animatie : actie \"%s\" (code %d)", buf, a + 1);
                            break;
                        }
                    std::uint8_t c = Classify(buf);
                    switch (RideClass(buf)) {
                        case Ride::Horse: s_Ride = Horse; break;
                        case Ride::Bike: s_Ride = Bike; break;
                        case Ride::Wheelie: s_Ride = Wheelie; break;
                        case Ride::Exit: s_Ride = Ground; break;
                        default: if (c != Ground) s_Ride = Ground; break; /* klimmen, zwemmen, zweven... : van het voertuig af */
                    }
                    if (s_Ride != Ground)
                        c = s_Ride;
                    const std::uint8_t old = s_Local.exchange(c, std::memory_order_relaxed);
                    if (c != old && s_Seen.fetch_add(1, std::memory_order_relaxed) < 40)
                        Logging.Log("[botw-coop] lokale animatie : reeks \"%s\" -> status %u", buf, c);
                } else if (list != 0 && name != nullptr && name->m_Str != nullptr) {
                    if (list == s_WatchList.load(std::memory_order_relaxed)) {
                        if (slot == 0)
                            RecordWatched(name->m_Str);
                        else if (StartsWith(name->m_Str, "WeakPoint"))
                            NoteWeakPoint(name->m_Str, slot);
                    }
                    /* Copie d'ennemi suivie : seule l'animation annoncee par l'autre joueur est jouee. */
                    if (!coop::enemy_life::OnSequenceStart(list, name->m_Str, slot, bank))
                        return;
                }
                Orig(list, a, b, name, slot, bank, flag);
            }
        };

#ifdef COOP_TEST_RUTA
        /*
         * Essai (ganon17) : getGanonBeastWeakPointIdxFromBody (main+0xbb1660 en 1.9.0, reconnue par sa comparaison a
         * « WeakPointLast » et son calcul sur les deux derniers chiffres du nom). Le jeu l'appelle avec un corps de la
         * Bete ; on compte les appels et l'indice rendu, pour savoir si une fleche atteint un corps WeakPoint.
         * Lecture seule : le resultat du jeu est rendu tel quel.
         */
        constexpr std::uintptr_t WeakPointIdxFromBody = 0xbb1660;
        std::atomic<std::uint32_t> s_WeakIdxCalls { 0 };
        std::atomic<std::int32_t> s_WeakIdxLast { -1 };

        HOOK_DEFINE_TRAMPOLINE(WeakPointIdxHook) {
            static int Callback(std::uintptr_t self, std::uintptr_t body) {
                const int index = Orig(self, body);
                const auto calls = s_WeakIdxCalls.fetch_add(1, std::memory_order_relaxed) + 1;
                const auto previous = s_WeakIdxLast.exchange(index, std::memory_order_relaxed);
                /* Journal : les 40 premiers appels, puis a chaque changement d'indice, puis tous les 256. */
                if (calls <= 40 || previous != index || (calls & 0xff) == 0)
                    Logging.Log("[botw-coop] test : zwakpuntindex gevraagd door het spel : %d (lichaam %lx, aanroep nr.%u)", index,
                        static_cast<unsigned long>(body), calls);
                return index;
            }
        };

#endif

        /*
         * main+0x67501c (1.9.0) parcourt les bits 0..17 de [this+0x80] dans l'ordre des corps physiques.
         * Le bit 17 correspond a WeakPointLast. Les noms WeakPointNNOn de l'ASList ont leurs propres indices.
         */
        constexpr std::uintptr_t BeastNearestWeakPoint = 0x67501c;
        struct BeastWeakPoints {
            std::uintptr_t m_Actor = 0;
            std::uint64_t m_Visit = 0;
            BeastEyeMasks m_Masks;
            std::uint32_t m_Frame = 0;
        };
        std::atomic_flag s_BeastWeakPointsLock = ATOMIC_FLAG_INIT;
        BeastWeakPoints s_BeastWeakPoints;
        struct BeastReplay {
            std::uintptr_t m_Actor = 0;
            std::uint64_t m_Visit = 0;
            std::uint64_t m_Until = 0;
            BeastEyeRequests m_Eyes;
        };
        BeastReplay s_BeastReplay;
        std::atomic<bool> s_BeastReplayEnabled { false };

        std::uint32_t ReadBeastDamageMask(std::uintptr_t slot) {
            /* main+0x6755f4 (DamageNN) prend la variable *slot et retire le bit a +8. */
            if (!coop::game::CanReadMemory(slot, sizeof(std::uintptr_t)))
                return 0xffffffffu;
            const auto variable = *reinterpret_cast<const std::uintptr_t*>(slot);
            if (!coop::game::CanReadMemory(variable, 8 + sizeof(std::uint32_t)))
                return 0xffffffffu;
            const auto bits = *reinterpret_cast<const std::uint32_t*>(variable + 8);
            return bits <= 0x3ffffu ? bits : 0xffffffffu;
        }

        BeastEyeMasks ReadBeastMasks(std::uintptr_t self) {
            BeastEyeMasks masks;
            masks.m_Active = *reinterpret_cast<const std::uint32_t*>(self + 0x80) & 0x3ffffu;
            masks.m_AfterDamageA = ReadBeastDamageMask(*reinterpret_cast<const std::uintptr_t*>(self + 0x48));
            masks.m_AfterDamageB = ReadBeastDamageMask(*reinterpret_cast<const std::uintptr_t*>(self + 0x50));
            return masks;
        }

        HOOK_DEFINE_TRAMPOLINE(BeastWeakAiHook) {
            static void Callback(std::uintptr_t self) {
                Orig(self);
                const auto actor = *reinterpret_cast<const std::uintptr_t*>(self + 8);
                const auto visit = coop::game::ReadLoadedStage().m_Revision;
                if (visit == 0 || s_BeastWeakPointsLock.test_and_set(std::memory_order_acquire))
                    return;
                const auto request = s_BeastReplay;
                const auto previous = s_BeastWeakPoints;
                s_BeastWeakPointsLock.clear(std::memory_order_release);

                auto masks = ReadBeastMasks(self);
                const bool valid = masks.m_AfterDamageB != 0xffffffffu;
                auto replayed = previous.m_Actor == actor && previous.m_Visit == visit ? previous.m_Masks.m_Replayed : 0u;
                if (valid)
                    replayed &= ~masks.m_AfterDamageB;
                /* Entre groupes, DamageNN retire aussi le bit de la liste persistante a +0x50. */
                const auto ready = ReadyBeastEyes(request.m_Eyes.m_Mask, masks, coop::config::g_BeastIntercycle);
                const bool intercycle = masks.m_Active == 0;
                if (valid && ready != 0 && request.m_Actor == actor && request.m_Visit == visit &&
                    s_BeastReplayEnabled.load(std::memory_order_acquire) && coop::clock::NowMs() < request.m_Until) {
                    int life = 0, maximum = 0;
                    std::uintptr_t lifePtr = 0;
                    if (coop::game::GetEnemyLife(actor, life, maximum, lifePtr) && maximum == 8 && life > 1) {
                        const int index = std::countr_zero(ready);
                        const auto bit = 1u << index;
                        using DamageEye = void (*)(std::uintptr_t, int);
                        const auto native = exl::util::GetMainModuleInfo().m_Total.m_Start + 0x6755f4;
                        reinterpret_cast<DamageEye>(native)(self, index);
                        masks = ReadBeastMasks(self);
                        if (masks.m_AfterDamageB != 0xffffffffu && !(masks.m_AfterDamageB & bit)) {
                            replayed |= bit;
                            int after = 0;
                            std::memcpy(&after, reinterpret_cast<const void*>(lifePtr), sizeof(after));
                            if (after == life) {
                                /* DamageNN retire l'oeil. Comptabiliser ce seul impact apres la confirmation native. */
                                --after;
                                std::memcpy(reinterpret_cast<void*>(lifePtr), &after, sizeof(after));
                            }
                            const auto elapsed = coop::clock::NowMs() - request.m_Eyes.m_Received[index];
                            Logging.Log("[botw-coop] ontmoeting : extern oog %02d toegepast door DamageNN (%d -> %d, "
                                "masker %08x, wachttijd %lu ms, %s)", index, life, after, masks.m_AfterDamageB,
                                static_cast<unsigned long>(elapsed), intercycle ? "tussen groepen" : "oog open");
                        }
                    }
                }
                masks.m_Replayed = replayed;
                if (!s_BeastWeakPointsLock.test_and_set(std::memory_order_acquire)) {
                    s_BeastWeakPoints = {actor, visit, masks, Frames()};
                    s_BeastWeakPointsLock.clear(std::memory_order_release);
                }
            }
        };
    }

    void Install() {
        StartSequenceHook::InstallAtOffset(StartSequence);
        Logging.Log("[botw-coop] lokale animatie : hook geplaatst op main+0x%lx", StartSequence);
#ifdef COOP_TEST_RUTA
        WeakPointIdxHook::InstallAtOffset(WeakPointIdxFromBody);
        Logging.Log("[botw-coop] test : hook geplaatst op getGanonBeastWeakPointIdxFromBody main+0x%lx", WeakPointIdxFromBody);
#endif
        BeastWeakAiHook::InstallAtOffset(BeastNearestWeakPoint);
    }

    bool ReadBeastWeakPoints(std::uintptr_t actor, BeastEyeMasks& masks) {
        if (s_BeastWeakPointsLock.test_and_set(std::memory_order_acquire))
            return false;
        const auto points = s_BeastWeakPoints;
        s_BeastWeakPointsLock.clear(std::memory_order_release);
        if (points.m_Visit == 0 || points.m_Visit != coop::game::ReadLoadedStage().m_Revision
            || points.m_Actor != actor || Frames() - points.m_Frame > 45)
            return false;
        masks = points.m_Masks;
        return true;
    }

    void RequestBeastEyes(std::uintptr_t actor, std::uint64_t visit, const BeastEyeRequests& eyes) {
        if (eyes.m_Mask == 0) {
            CancelBeastEyes();
            return;
        }
        if (s_BeastWeakPointsLock.test_and_set(std::memory_order_acquire))
            return;
        s_BeastReplay = {actor, visit, coop::clock::NowMs() + 500, eyes};
        s_BeastReplayEnabled.store(true, std::memory_order_release);
        s_BeastWeakPointsLock.clear(std::memory_order_release);
    }

    void CancelBeastEyes() {
        s_BeastReplayEnabled.store(false, std::memory_order_release);
    }

    std::uint32_t WeakIndexCalls(std::int32_t* last) {
#ifdef COOP_TEST_RUTA
        if (last != nullptr)
            *last = s_WeakIdxLast.load(std::memory_order_relaxed);
        return s_WeakIdxCalls.load(std::memory_order_relaxed);
#else
        if (last != nullptr)
            *last = -1;
        return 0;
#endif
    }

    void OnFrame() {
        s_Frames.fetch_add(1, std::memory_order_relaxed);
        coop::game::PlayerState st;
        const auto actor = coop::game::ReadPlayer(st) ? st.m_PlayerActor : 0;
        const auto list = actor != 0 ? *reinterpret_cast<const std::uintptr_t*>(actor + Actor_ASList) : 0;
        /* Nieuwe Link (laden, teleport, doodgaan tijdens het rijden) : zijn eerste reeks kan al begonnen zijn, dus de oude
           rijstand niet meenemen (review 21-12-2026). Actor 0 telt niet : even geen speler is nog geen nieuwe. */
        static std::uintptr_t s_LastList = 0;
        if (list != 0 && list != s_LastList) {
            s_LastList = list;
            s_Ride = Ground;
            s_Local.store(Ground, std::memory_order_relaxed);
        }
        s_PlayerList.store(list, std::memory_order_relaxed);
        coop::champion_fx::SetLocalActor(actor);
    }

    void Watch(std::uintptr_t list) {
        if (s_WatchList.exchange(list, std::memory_order_relaxed) != list) {
            while (s_WatchLock.test_and_set(std::memory_order_acquire)) { }
            s_WatchSeq.fetch_add(1, std::memory_order_acq_rel);
            s_WatchName[0] = '\0';
            s_WatchCount.store(0, std::memory_order_relaxed);
            s_WeakMask.store(0, std::memory_order_relaxed);
            s_WatchSeq.fetch_add(1, std::memory_order_release);
            s_WatchLock.clear(std::memory_order_release);
        }
    }

    std::uint32_t Watched(char* out, std::size_t cap, std::uint32_t* startFrame) {
        if (out == nullptr || cap == 0)
            return 0;
        for (int tries = 0; tries < 4; tries++) {
            const auto before = s_WatchSeq.load(std::memory_order_acquire);
            if (before & 1)
                continue;
            const auto count = s_WatchCount.load(std::memory_order_relaxed);
            const auto frame = s_WatchFrame.load(std::memory_order_relaxed);
            std::size_t i = 0;
            for (; i + 1 < cap && i < sizeof(s_WatchName) - 1 && s_WatchName[i] != '\0'; i++)
                out[i] = s_WatchName[i];
            out[i] = '\0';
            if (s_WatchSeq.load(std::memory_order_acquire) == before) {
                if (startFrame != nullptr)
                    *startFrame = frame;
                return count;
            }
        }
        out[0] = '\0';
        return 0;
    }

    std::uint32_t Frames() {
        return s_Frames.load(std::memory_order_relaxed);
    }

    std::uint32_t WeakMask(std::uint32_t* events) {
        if (events != nullptr)
            *events = s_WeakEvents.load(std::memory_order_relaxed);
        return s_WeakMask.load(std::memory_order_relaxed);
    }

    void ReleaseGuard() {
        if (g_LocalGuard.exchange(false, std::memory_order_relaxed) && s_GuardLogs.fetch_add(1, std::memory_order_relaxed) < 60)
            Logging.Log("[botw-coop] lokale animatie : schild omlaag (ZL los)");
    }

    std::uint8_t Local() {
        const auto c = s_Local.load(std::memory_order_relaxed);
        return (c == Ground || c == Sneak) && g_LocalGuard.load(std::memory_order_relaxed) && g_LocalShield.load(std::memory_order_relaxed) ? Guard : c;
    }

    const char* ActionSequence(std::uint8_t code, int& holdMs) {
        if (code == 0 || code > ActionCount)
            return nullptr;
        holdMs = Actions[code - 1].m_HoldMs;
        return Actions[code - 1].m_Puppet;
    }

    const char* PuppetSequence(std::uint8_t c) {
        switch (c) {
            case Climb: return "Climb";
            case ClimbWait: return "ClimbWait";
            case Swim: return "Swim";
            case SwimWait: return "SwimWait";
            case SwimDash: return "SwimDash";
            case Glide: return "Glide";
            case Fall: return "Fall";
            /* Surf : sequence ajoutee au pantin une fois la taille de sa liste corrigee (NOTES 5.59). */
            case Surf: return "Surf";
            case Guard: return "Guard";
            case Wheelie: return "BikeWheelie";
            case Slide: return "Slide";
            default: return nullptr;
        }
    }

}
