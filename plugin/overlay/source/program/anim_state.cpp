#include "anim_state.hpp"

#include "champion_fx.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "enemy_life.hpp"
#include "game.hpp"
#include "puppet_pose.hpp"
#include "pvp.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <bit>
#include <cstring>
#include <string_view>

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
            if (std::strcmp(n, "ParashawlGlide") == 0 || std::strcmp(n, "SurfingOnPara") == 0 || std::strcmp(n, "ParaEquipOn") == 0)
                return Glide;
            if (std::strcmp(n, "Fall") == 0 || std::strcmp(n, "ParaEquipOff") == 0 || StartsWith(n, "SlippingDown")
                || std::strcmp(n, "JumpHorseRide") == 0) /* van het zadel gesprongen : hij hangt al in de lucht */
                return Fall;
            if (StartsWith(n, "Surfing") || std::strcmp(n, "BowBoardLower") == 0) /* benen terwijl hij op het schild de boog spant */
                return Surf;
            if (std::strcmp(n, "SquatWait") == 0 || std::strcmp(n, "SquatMove") == 0 || std::strcmp(n, "SquatAtnMove") == 0
                || StartsWith(n, "SquatBow")) /* anders stond de pop op zodra Link gehurkt de boog spande (proef 22-12-2026) */
                return Sneak;
            if (std::strcmp(n, "Slide") == 0 || std::strcmp(n, "SlideBrake") == 0)
                return Slide;
            return Ground;
        }

        /*
         * Standen die alleen de pop toont (Shown). Een houding staat bij de echte Link in een eigen sleuf naast het
         * lopen (sleuf 0 = onderlichaam, 1 = bovenlichaam, 2 = een arm ; Player_Link.bmodellist), daarom leest OnFrame
         * elk beeld welke reeks er in de sleuven 0..2 loopt. Namen : ASList Player van GameROMPlayer 1.9.0.
         */
        struct ShownName {
            const char* m_Name;
            std::uint8_t m_State;
            bool m_Prefix = false;
        };
        constexpr ShownName ShownNames[] = {
            { "SurfingAir", SurfAir },         { "SurfingJump", SurfAir },        { "SurfingOnFall", SurfAir },
            { "SurfingOnPara", Glide },        { "Surfing", Surf, true },         { "CutShieldRide", Surf },
            { "LadderWait", LadderWait },      { "LadderDown", LadderDown, true }, { "LadderUp", LadderUp, true },
            { "LadderJump", LadderUp },        { "Push", Push },                  { "PushRoll", Push },
            { "StaminaOut", Tired },           { "Freeze", Frozen },              { "SquatBowWait", SneakAim },
            { "SquatBowTurn", SneakAim },      { "GrabPouchUpper", CarryItem },   { "GrabReady", Carry },
            { "GrabUp", Carry },               { "GrabWait", Carry },             { "BowCharge", Aim },
            { "ItemCommonReady", RuneReady },  { "ItemCommonStart", RuneReady },  { "ItemBombReady", RuneReady },
            { "ItemBombStart", RuneReady },    { "ItemMagneCatchStart", RuneMagnesis }, { "MagneCatchWait", RuneMagnesis },
            { "ItemScopeReady", Scope },       { "WaitHotCold", Cold },
            { "WaitAttention", Lock },         { "MoveAttention", Lock },         { "TurnAttention", Lock },
            { "CutChargeWait", Charging },     { "CutChargeMove", Charging },     { "CutChargeLswordSpin", Spin },
            { "WeaponThrowCharge", ThrowAim }, { "HorseCall", Whistle },          { "CallComeon", Whistle },
            { "CallStay", Whistle },           { "Talk", Talk },                  { "WaitDamage", Hurt },
            { "WaitUnsteady", Unsteady },      { "SelfCameraPause", SelfCam },    { "SheikPadLookPad", PadLook },
            { "SheikPadLookWaist", PadLook },  { "SheikPadLookPicture", PadPicture }, { "SheikPadLookPictureLoop", PadPicture },
            { "SheikPadSet", PadSet },         { "SheikPadDownLoadReady", PadSet }, { "SwimWaterfallUp", Waterfall },
            { "WakeBoarding", SandSeal },      { "WakeBoardAir", SandSeal },
            { "MoveUnsteadyUpper", MoveUnsteady }, { "ClimbTreeTopSharp", TreeTop }, { "RunZoraRide", ZoraRide },
        };

        std::uint8_t ShownFor(const char* n) {
            for (const auto& s : ShownNames)
                if (s.m_Prefix ? StartsWith(n, s.m_Name) : std::strcmp(n, s.m_Name) == 0)
                    return s.m_State;
            return Ground;
        }

        /* In welke sleuf fluiten loopt is niet gemeten : daarvoor kijken we in alle sleuven. */
        constexpr int BodySlots = 3, AllSlots = 8;
        bool IsCall(const char* n) { return ShownFor(n) == Whistle; }

        /* Elke reeksnaam een keer in het log, met zijn sleuf : een totaalplafond was op voor het surfen begon. */
        bool FirstTime(const char* name, int slot) {
            constexpr std::uint32_t Size = 1024;
            static std::atomic<std::uint32_t> s_Known[Size] = {};
            std::uint32_t h = 2166136261u + static_cast<std::uint32_t>(slot);
            for (const char* p = name; *p != '\0'; p++)
                h = (h ^ static_cast<std::uint8_t>(*p)) * 16777619u;
            h |= 1u;
            for (std::uint32_t i = 0; i < Size; i++) {
                std::uint32_t seen = 0;
                if (s_Known[(h + i) % Size].compare_exchange_strong(seen, h, std::memory_order_relaxed))
                    return true;
                if (seen == h)
                    return false;
            }
            return false;
        }

        /*
         * Naam van de reeks die nu loopt in sleuf slot, bank bank ; leeg als er geen is. Zoals main+0x149f1f0 (stoppen) en
         * main+0x14bb0bc (naam) : lijst+0xb8 aantal sleuven, +0xc0 sleuven van 0x50 ; sleuf+0x20 aantal banken, +0x28
         * banken van 0x98 ; bank+0x18 leeg = er loopt niets, bank+0 -> +8 SafeString met de naam.
         */
        template<typename T>
        T Read(std::uintptr_t address) { return *reinterpret_cast<const T*>(address); }

        bool Plausible(std::uintptr_t p) { return p > 0x10000000ull && p < 0x8000000000ull && (p & 7) == 0; }

        const char* RunningSequence(std::uintptr_t list, int slot, int bank) {
            const auto slots = Read<std::uintptr_t>(list + 0xc0);
            if (!Plausible(slots) || slot >= Read<std::int32_t>(list + 0xb8))
                return "";
            const auto s = slots + static_cast<std::uintptr_t>(slot) * 0x50;
            const auto banks = Read<std::uintptr_t>(s + 0x28);
            if (!Plausible(banks) || bank >= Read<std::int32_t>(s + 0x20))
                return "";
            const auto b = banks + static_cast<std::uintptr_t>(bank) * 0x98;
            const auto sequence = Read<std::uintptr_t>(b);
            if (Read<std::uintptr_t>(b + 0x18) == 0 || !Plausible(sequence))
                return "";
            const auto name = Read<const char*>(sequence + 0x10);
            return name != nullptr ? name : "";
        }

        /* WaitHotCold is een reeks voor allebei ; het gezicht en de stem erbij heten wel anders (FaceHotWaitRandom,
           VoiceWaitHot tegenover FaceColdWaitRandom, VoiceWaitCold). */
        std::atomic<bool> s_FeelsHot { false };
        void NoteWeather(const char* name) {
            if (std::strcmp(name, "FaceHotWaitRandom") == 0 || std::strcmp(name, "VoiceWaitHot") == 0)
                s_FeelsHot.store(true, std::memory_order_relaxed);
            else if (std::strcmp(name, "FaceColdWaitRandom") == 0 || std::strcmp(name, "VoiceWaitCold") == 0)
                s_FeelsHot.store(false, std::memory_order_relaxed);
        }

        std::atomic<std::uint8_t> s_Shown { Ground };
        std::atomic<std::uint8_t> s_ShownSent { Ground };
        int s_CarryLooks = 0; /* beelden gekeken wat hij optilt */
        std::uint8_t s_Carries = Carry;
        int s_WhistleFrames = 0;
        std::atomic<bool> s_InAir { false }; /* sleuf 0 springt of valt */
        std::atomic<bool> s_Rolls { false }; /* sleuf 0 : rolt van een helling */
        std::atomic<bool> s_OnZora { false }; /* zit op de rug van de Zora (Vah Ruta) */
        std::atomic<std::uint8_t> s_RideDoes { HoldNone }; /* HoldRideCharge..HoldRideBoost, uit de reeks in sleuf 0..2 */

        std::uint8_t RideDoes(const char* n) {
            return std::strcmp(n, "CutChargeWaitHorseRide") == 0 ? HoldRideCharge : std::strcmp(n, "MotorcycleDrift") == 0 ? HoldRideDrift
                : std::strcmp(n, "MotorcycleSlide") == 0 ? HoldRideSlide : std::strcmp(n, "MotorcycleDashWait") == 0 ? HoldRideBoost : HoldNone;
        }

        /* Draagt Link een runebom ? GrabWait kiest zijn clip zelf ; van buiten zien we het aan de bom in zijn handen. */
        bool BombInHands(const coop::game::PlayerState& st) {
            constexpr const char* Names[] = { "RemoteBomb", "RemoteBomb2", "RemoteBombCube", "RemoteBombCube2" };
            const float chest[3] = { st.m_Pos[0], st.m_Pos[1] + 1.2f, st.m_Pos[2] };
            for (const char* name : Names)
                if (coop::game::FindActor(name, chest, 1.4f) != 0)
                    return true;
            return false;
        }

        /* Ton, pot of Kokko die al van de grond is, vlak boven hem ; iets dat ernaast staat telt niet. */
        struct Lifted {
            const float* m_Feet;
            std::uint8_t m_Kind = Carry;
        };
        bool OnLiftedScan(const coop::game::ActorInfo& info, void* user) {
            auto* l = static_cast<Lifted*>(user);
            const float dx = info.m_Pos[0] - l->m_Feet[0], dy = info.m_Pos[1] - l->m_Feet[1], dz = info.m_Pos[2] - l->m_Feet[2];
            if (info.m_Name == nullptr || dx * dx + dz * dz > 0.9f * 0.9f || dy < 0.8f || dy > 3.0f)
                return false;
            if (std::strstr(info.m_Name, "Barrel") != nullptr)
                l->m_Kind = CarryBarrel;
            else if (std::strstr(info.m_Name, "Pot") != nullptr || std::strstr(info.m_Name, "Kokko") != nullptr)
                l->m_Kind = CarryPot;
            return l->m_Kind != Carry;
        }

        /*
         * Zitten bij een kampvuur en koken zijn filmpjes : geen reeks zegt dat Link zit. Zijn heup wel (clip Demo007_1-C01 : 0,98 m
         * staand, 0,47 zittend). Bij het koken tot de juichreeks begint ; die gaat als actie.
         */
        std::uint8_t EventPose(std::uintptr_t player, std::uintptr_t list) {
            static bool s_Sits = false, s_Low = false, s_Cooked = false;
            const auto together = coop::cutscene::Together();
            if (together == coop::cutscene::Shared::None || player == 0 || list == 0) {
                s_Sits = s_Low = s_Cooked = false;
                return Ground;
            }
            if (together == coop::cutscene::Shared::Cook) {
                s_Cooked |= StartsWith(RunningSequence(list, 0, 0), "Get");
                return s_Cooked ? Ground : Cooking;
            }
            static coop::game::Bone s_Hip;
            float hip[12] = {};
            if (!coop::game::ReadBone(player, "Skl_Root", s_Hip, hip))
                return Ground;
            const float y = hip[7];
            s_Low = s_Sits && (s_Low || y < 0.55f);
            const bool sits = y > 0.1f && y < (s_Low ? 0.6f : 0.85f);
            static int s_Logs = 0;
            if (sits != s_Sits && s_Logs++ < 40)
                Logging.Log("[botw-coop] lokale animatie : %s bij het vuur (heup %.2f)", sits ? "gaat zitten" : "staat op", static_cast<double>(y));
            s_Sits = sits;
            return sits ? SitFire : Ground;
        }

        void UpdateShown(std::uintptr_t player, std::uintptr_t list, const coop::game::PlayerState& st) {
            std::uint8_t c = Ground;
            bool inAir = false, leaps = false, rolls = false, onZora = false;
            std::uint8_t ride = HoldNone;
            for (int slot = 0; slot < AllSlots && list != 0; slot++)
                for (int bank = 0; bank < 4; bank++) {
                    const char* name = RunningSequence(list, slot, bank);
                    if (slot >= BodySlots) {
                        if (IsCall(name) && (c == Ground || c == Lock))
                            c = Whistle;
                        continue;
                    }
                    if (slot == 0 && (std::strcmp(name, "Jump") == 0 || std::strcmp(name, "Fall") == 0 || std::strcmp(name, "SurfingAir") == 0
                                      || std::strcmp(name, "SurfingJump") == 0))
                        inAir = true;
                    leaps |= slot == 0 && (std::strcmp(name, "BackJump") == 0 || StartsWith(name, "CutJump"));
                    rolls |= slot == 0 && std::strcmp(name, "SlippingDown") == 0;
                    onZora |= std::strcmp(name, "RunZoraRide") == 0;
                    if (const std::uint8_t does = RideDoes(name); does != HoldNone && ride != HoldRideCharge)
                        ride = does;
                    /* bovenlijf gaat voor onderlichaam ; alleen "kijkt naar zijn doel" zegt niets over het bovenlijf */
                    if (const std::uint8_t found = ShownFor(name); found != Ground && (found != Lock || c == Ground))
                        c = found;
                }
            g_LocalAir.store(inAir || leaps, std::memory_order_relaxed);
            if (c == Cold && s_FeelsHot.load(std::memory_order_relaxed))
                c = Hot;
            /* Fluiten tijdens het rennen : bij elke tik op B kan de reeks een paar beelden weg zijn. */
            if (c == Whistle)
                s_WhistleFrames = 8;
            else if (s_WhistleFrames > 0 && --s_WhistleFrames > 0 && (c == Ground || c == Lock))
                c = Whistle;
            if (c != Carry) {
                s_CarryLooks = 0;
            } else {
                /* Tijdens het optillen is het ding er nog niet of nog niet van de grond : tot 30 beelden blijven kijken. */
                if (s_CarryLooks == 0)
                    s_Carries = Carry;
                if (s_CarryLooks < 30 && s_Carries == Carry) {
                    if (s_CarryLooks++ < 10 && BombInHands(st)) {
                        s_Carries = CarryBomb;
                    } else {
                        Lifted lifted { st.m_Pos };
                        coop::game::ForEachListedActor(OnLiftedScan, &lifted);
                        s_Carries = lifted.m_Kind;
                    }
                }
                c = s_Carries;
            }
            if (const std::uint8_t pose = EventPose(player, list); pose != Ground)
                c = pose;
            s_InAir.store(inAir, std::memory_order_relaxed);
            s_Rolls.store(rolls, std::memory_order_relaxed);
            s_OnZora.store(onZora, std::memory_order_relaxed);
            s_RideDoes.store(ride, std::memory_order_relaxed);
            s_Shown.store(c, std::memory_order_relaxed);
        }

        /*
         * Rijden (paard, motor) : een rit duurt lang zonder nieuwe reeks, dus de toestand blijft staan tot een reeks
         * die duidelijk "niet meer rijden" betekent. Namen uit de ASList Player (Player.baslist, 1.9.0) : de motor deelt
         * veel reeksen met het paard (AimHorse*, Cut*HorseRide...) ; die houden de toestand zoals hij is. Op- en afstappen
         * (On, Off) gaan pas een paar beelden later in, als de kant bekend is (StepRide).
         */
        enum class Ride : std::uint8_t { None, Horse, Bike, Wheelie, Keep, Exit, On, Off };

        Ride RideClass(const char* n) {
            if (std::strcmp(n, "MotorcycleWheelie") == 0)
                return Ride::Wheelie;
            if (StartsWith(n, "Motorcycle"))
                return Ride::Bike;
            if (StartsWith(n, "HorseRun") || std::strcmp(n, "HorseWait") == 0 || StartsWith(n, "Horse_"))
                return Ride::Horse;
            if (std::strcmp(n, "RideonWaitHorse") == 0 || std::strcmp(n, "RideonRunHorse") == 0 || std::strcmp(n, "RideonAboveHorse") == 0)
                return Ride::On;
            if (std::strcmp(n, "DismountHorse") == 0)
                return Ride::Off;
            /* Eraf geslagen (zonder DismountHorse) of gewoon te voet bezig ; namen uit de ASList « Player » van 1.9.0. */
            static constexpr const char* OnFoot[] = {
                "DamageL", "DamageLStand", "DamageM", "LandDamage", "LandDamageStand", "DeadRagdoll", "WaitAttention",
                "MoveAttention", "CutS1", "CutS2", "CutS3", "CutS4", "CutSF", "CutDash", "CutJumpSt", "BackJump", "Step", "FrontRoll",
            };
            for (const char* name : OnFoot)
                if (std::strcmp(n, name) == 0)
                    return Ride::Exit;
            if (std::strcmp(n, "JumpHorseRide") == 0 || std::strcmp(n, "Wait") == 0 || std::strcmp(n, "Move") == 0
                || std::strcmp(n, "Dash") == 0 || std::strcmp(n, "Land") == 0 || std::strcmp(n, "Jump") == 0
                || std::strcmp(n, "CutJumpHorseRide") == 0 || std::strcmp(n, "Fall") == 0 || std::strcmp(n, "Dead") == 0 || std::strcmp(n, "HorseDead") == 0)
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
            ActionKind m_Kind = ActionKind::Whole;
        };
        constexpr Action Actions[] = {
            { "CutS1", "CutS1", 600 },       { "CutS2", "CutS2", 600 },       { "CutS3", "CutS3", 700 },
            { "CutSF", "CutSF", 900 },       { "CutDash", "CutDash", 800 },   { "CutFall", "CutFall", 900 },
            { "CutJumpSt", "CutJump", 900 }, { "BowCharge", "BowCharge", 2000, ActionKind::ByState }, { "BowShoot", "BowShoot", 600, ActionKind::ByState },
            { "Jump", "Jump", 700 },         { "GuardJust", "GuardJust", 600 },
            /* Codes 12..16 : geraakt, neergaan en opstaan (pantin : DamageS/M/L, Dead, GetUp ; build_puppet.py).
               DamageL eindigt liggend : blijft liggen tot het opstaan (DamageLStand) binnenkomt. */
            { "DamageS", "DamageS", 600 },   { "DamageM", "DamageM", 900 },   { "DamageL", "DamageL", 3000 },
            { "Dead", "Dead", 3000 },        { "DamageLStand", "GetUp", 1300 },
            /* Code 17 : klap op het schild (geen reeks van de speler : pvp.cpp zet hem zelf, ActGuardHit). */
            { "#GuardHit", "GuardHit", 500, ActionKind::Upper },
            /* Codes 18..27 (21-12-2026, speltest : de opgeladen draaiaanval deed geen schade) : meer aanvallen uit de
               ASList Player van GameROMPlayer. Een ouder module kent deze codes niet en negeert ze. */
            { "CutCharge", "CutCharge", 1000 }, { "CutChargeF", "CutCharge", 1000 },
            { "CutChargeLswordSpin", "CutCharge", 1500, ActionKind::ByState }, { "CutJustRush", "CutRush", 1300 },
            { "CutJustFinish", "CutJustEnd", 900 },  { "CutAfterJust", "CutJust", 600 },
            { "CutS4", "CutS3", 700 },          { "CutNinja", "CutNinja", 800 },
            { "CutReverse", "GuardBreak", 900, ActionKind::Standing }, /* wapen ketst af : terugslag, geen slag */
            { "CutAfterJump", "CutJump", 900 },
            /* 28, 29 : slagen te paard. */
            { "CutHorseRide", "CutS1", 700, ActionKind::RideCut },   { "CutJumpHorseRide", "CutJump", 900 },
            /* 30..32 (21-12-2026) : achterwaartse salto, zijsprong (Z-targeting) en rol. De richting van de stap kiest
               de ontvanger uit de beweging (remote_actor.cpp, StepNames). */
            { "BackJump", "BackJump", 800 },    { "Step", "StepL", 500 },     { "FrontRoll", "Roll", 600 },
            /* 33..36 : sprongen te paard (build_puppet.py) ; het paard van de partner springt mee (horse.cpp). */
            { "Horse_Jump_Gear_3", "HorseJump3", 1200 },   { "Horse_Jump_Gear_3_S", "HorseJump3S", 1070 },
            { "Horse_Jump_Gear_Top", "HorseJumpT", 1040 }, { "Horse_Jump_Gear_Top_S", "HorseJumpTS", 1000 },
            /* 37.. (nl.7.11) : duur = lengte van de clip in Player_Animation.sbfres (30 beelden/s), soms ingekort. */
            { "GrabThrow", "LiftThrow", 900 },  { "GrabPut", "LiftPut", 800 },
            { "ItemCommonStart", "RuneUse", 430, ActionKind::Upper }, { "ItemBombStart", "RuneUse", 430, ActionKind::Upper },
            { "SurfingOn", "SurfOn", 400 },     { "SurfingOnFall", "SurfOn", 400 },
            { "SurfingJump", "SurfJump", 800 }, { "SurfingLand", "SurfLand", 460 },
            { "SurfingOff", "SurfOff", 330 },   { "CutShieldRide", "SurfSpin", 1500 },
            { "ClimbJump", "ClimbJump", 1100 }, { "ClimbEd", "ClimbEd", 800 },
            { "ClimbJumpOff", "ClimbOff", 460 }, { "ClimbJumpOffSt", "ClimbOff", 460 },
            { "SwimJump", "SwimJump", 660 },    { "SwimJumpSt", "SwimJump", 660 },
            { "SwimHangClimb", "SwimEd", 930 }, { "SwimAttack", "SwimSpin", 1500 },
            { "WaterDiveJump", "Dive", 1000 },  { "LandDamage", "LandHard", 1300, ActionKind::Standing },
            { "LandDamageStand", "LandHardUp", 1100, ActionKind::Standing }, { "WeaponThrow", "Toss", 800, ActionKind::UpperMelee },
            { "GetTreasurebox_Kick", "ChestKick", 1450, ActionKind::Standing }, { "GetTreasurebox_Kick_Damage", "ChestKick", 1450, ActionKind::Standing },
            { "GetTreasurebox_Unlock", "ChestOpen", 1450, ActionKind::Standing }, { "GetTreasurebox_Unlock_Conductor", "ChestOpen", 1450, ActionKind::Standing },
            { "Get", "Get", 1100, ActionKind::Standing },             { "GetCookingGood", "CookGood", 6000, ActionKind::Standing },
            { "GetCookingVeryGood", "CookGreat", 6000, ActionKind::Standing }, { "GetCookingBad", "CookBad", 6500, ActionKind::Standing },
            { "HorseCall", "HorseCall", 1800, ActionKind::ByState }, { "FreezeBreak", "Unfreeze", 800 },
            { "DamageShock", "DamageM_F", 900 }, { "LadderUpEd", "LadderEd", 1000 },
            { "DoorPushDouble", "DoorPushD", 830 }, { "DoorPushOpenL", "DoorPush", 830 }, { "DoorPushOpenR", "DoorPushR", 830 },
            /* nl.7.11, tweede ronde : alles wat een medespeler verder nog ziet. Nieuwe altijd achteraan. */
            { "#Eat", "Eat", 3600, ActionKind::Soft }, /* geen reeks van de speler : NoteRemoteAction bij MEAL */
            { "WeaponEquipOn", "EquipOn", 500, ActionKind::UpperHeld },
            { "WeaponEquipOff", "EquipOff", 560, ActionKind::UpperHeld }, { "GuardBreak", "GuardBreak", 1200 },
            { "GuardFailHit", "GuardHit", 500, ActionKind::Upper },
            { "LookAround", "LookAround", 6400, ActionKind::Soft },
            { "TalkHello", "TalkHello", 1000, ActionKind::Soft }, { "TalkYes", "TalkYes", 730, ActionKind::Soft },
            { "TalkEmbarrass", "TalkShy", 3200, ActionKind::Soft },
            { "TalkSurprise", "TalkWow", 2600, ActionKind::Soft },
            { "TalkHandOver", "TalkGive", 930, ActionKind::Soft }, /* deze twee zonder de handen in de zij : gesture.hpp, LengthMs */
            { "TalkingL", "TalkLong", 2500, ActionKind::Soft }, { "TalkingS", "TalkShort", 1600, ActionKind::Soft },
            { "TalkWeaponShowSword", "TalkShow_S", 5300, ActionKind::Soft },
            { "TalkWeaponShowLsword", "TalkShow_L", 5300, ActionKind::Soft },
            { "TalkWeaponShowSpear", "TalkShow_P", 5300, ActionKind::Soft },
            { "TalkWeaponShowBow", "TalkShow_B", 5300, ActionKind::Soft },
            { "TalkSheikPadShowOn", "TalkSlate", 5300, ActionKind::Soft },
            { "TalkSheikPadShowOff", "TalkSlateOff", 1300, ActionKind::Soft }, { "CutJumpLand", "CutLand", 700 },
            { "CutFallLand", "CutFallLand", 900 }, { "SurfingStagger", "SurfStagger", 700 },
            { "SurfingNG", "SurfOff", 400 }, { "JumpStagger", "Stagger", 1000, ActionKind::Standing },
            { "Land", "Land", 300, ActionKind::Soft }, { "StaminaOutEd", "TiredEnd", 900, ActionKind::Standing },
            { "WallOff", "WallOff", 330, ActionKind::Standing },
            { "WallOffSquat", "WallOff", 330, ActionKind::Standing }, { "SwimWaterfallJump", "WaterfallJump", 800 },
            { "SwimDead", "SwimDead", 3000 }, { "SheikPadSetOff", "PadSetOff", 4100, ActionKind::Standing },
            { "SheikPadTouch", "PadTouch", 1700, ActionKind::Standing },
            { "SheikPadTouchOff", "PadTouchOff", 1700, ActionKind::Standing },
            { "SheikPadEquipOff", "PadOff", 1000, ActionKind::Soft },
            { "SheikPadDownLoad", "PadLoad", 4500, ActionKind::Standing },
            { "DoorSlideOpenL", "DoorSlideL", 830, ActionKind::Standing },
            { "DoorSlideOpenR", "DoorSlideR", 830, ActionKind::Standing },
            { "Warp", "Warp", 3200, ActionKind::Standing },
            { "LiftPutPouchL", "PotPut", 1400, ActionKind::Standing },
            { "ItemEquipLeft", "Take", 500, ActionKind::Soft }, { "ItemEquipRight", "Take", 500, ActionKind::Soft },
            { "ItemEquipBoth", "Take", 500, ActionKind::Soft }, { "Horse_Move_Soothe", "HorseSoothe", 800 },
            { "Horse_Rodeo", "HorseRodeo", 1000 }, { "JumpHorseRide", "BikeJump", 700 },
            { "WeaponThrowCatch", "Catch", 900, ActionKind::Standing },
            { "CutChargeHorseRide", "CutS1", 900, ActionKind::RideCut },
            { "CutRodeoRush", "CutS1", 700, ActionKind::RideCut },
            { "CutRodeoFinish", "CutS1", 900, ActionKind::RideCut }, { "WakeBoardOn", "SealOn", 1500 },
            /* nl.7.12 : op- en afstappen (geen reeks van de speler : StepRide kiest de kant), eraf springen, het paard zelf. */
            { "#RideOnL", "RideOnL", 1500, ActionKind::Standing },   { "#RideOnR", "RideOnR", 1500, ActionKind::Standing },
            { "#RideOnLF", "RideOnLF", 1500, ActionKind::Standing }, { "#RideOnRF", "RideOnRF", 1500, ActionKind::Standing },
            { "#RideOnF", "RideOnF", 1300, ActionKind::Standing },   { "#RideOnB", "RideOnB", 1500, ActionKind::Standing },
            { "#RideOnU", "RideOnU", 700, ActionKind::Standing },    { "#BikeOnL", "BikeOnL", 1200, ActionKind::Standing },
            { "#BikeOnR", "BikeOnR", 1200, ActionKind::Standing },   { "#BikeOnB", "BikeOnB", 1500, ActionKind::Standing },
            { "#BikeOnU", "BikeOnU", 700, ActionKind::Standing },
            { "#RideOffL", "RideOffL", 1000 }, { "#RideOffR", "RideOffR", 1000 }, { "#RideOffB", "RideOffB", 1000 },
            { "#BikeOffL", "BikeOffL", 1000 }, { "#BikeOffR", "BikeOffR", 1000 },
            { "#RideJump", "RideJump", 700 },   { "JumpWaitHorseRide", "RideReady", 500 },
            { "Horse_Crash", "HorseCrash", 1560 }, { "Horse_Move_Slip", "HorseSlip", 800 },
            { "Horse_Courbette", "HorseRear", 1900 }, { "HorseDead", "RideDead", 8000 },
            { "MotorcycleFall", "BikeFall", 500 }, { "MotorcycleLand", "BikeLand", 400 },
            /* Rust : het lijf heet gewoon "Wait", maar het gezicht (sleuf 3) heeft per beweging een eigen reeks. */
            { "FaceRandomNemui", "IdleYawn", 15000, ActionKind::Soft }, { "FaceRandomRelaxUpper", "IdleStretch", 7300, ActionKind::Soft },
            { "FaceRandomKinnikujiman", "IdleFlex", 6300, ActionKind::Soft }, { "FaceRandomWipeHand", "SneakWipe", 5400, ActionKind::Soft },
            /* Remmen, omdraaien en neerkomen na een zijsprong, salto of glijpartij. */
            { "Brake", "Brake", 270, ActionKind::Standing }, { "Turn", "Brake", 270, ActionKind::Standing },
            { "StepLand", "StepEdB", 460, ActionKind::Standing }, { "BackJumpLand", "BackJumpEd", 860, ActionKind::Standing },
            { "SlideLand", "SlideEd", 400, ActionKind::Standing },
            /* De Sheikah Slate pakken en weer aan de riem hangen (sleuf 2 : alleen de arm). */
            { "ItemEquipLeftOn", "SlateOn", 400, ActionKind::Upper }, { "ItemEquipLeftOff", "SlateOff", 930, ActionKind::Upper },
            /* nl.7.14 : lichte klap in de beweging (ook te paard) en gehurkt, uitglijden op een natte wand, over de rand naar
               beneden klimmen, ladder af en omhoog springen, tegen een wand op rennen. */
            { "DamageSUpper", "HitUp", 560, ActionKind::Upper }, { "SquatDamage", "SneakHit", 560 },
            { "ClimbSlip", "ClimbSlip", 900 },  { "GroundDownToWall", "ClimbDown", 760 },
            { "LadderLand", "LadderLand", 440 }, { "LadderJump", "LadderJump", 1000 },
            { "WallDashSt", "WallDash", 500 },
            /* V1.1 : paraglider open en dicht, een trede of rand op, nieuwe pijl op de boog. */
            { "ParaEquipOn", "GlideOn", 900 },  { "ParaEquipOff", "GlideOff", 400 },
            { "Stair", "StairUp", 330 },        { "BowReload", "Load", 200, ActionKind::ByState },
            /* Paard aansporen (zijn eigen paard houdt de gang) en kalmeren tijdens het temmen. */
            { "Horse_Move_Gear_0_Go", "HorseSpur1", 700 }, { "Horse_Move_Gear_1_Go", "HorseSpur1", 700 },
            { "Horse_Move_Gear_2_Go", "HorseSpur2", 700 }, { "Horse_Move_Shift_Go", "HorseSpur2", 700 },
            { "Horse_Move_Gear_3_Go", "HorseSpur3", 600 }, { "Horse_Move_Gear_Top_Go", "HorseSpur3", 600 },
            { "Horse_Rodeo_Soothe", "HorseCalm", 800 },
            /* Boomtop, ladder afstappen, zandrob, Zora, grijpen zonder wapen, rondkijken bij een vijand, kaart wegklappen. */
            { "ClimbTreeEdSharp", "TreeTopEd", 800 },      { "ClimbTreeTurnSharp", "TreeTurn", 1500 },
            { "LadderDownSt", "LadderDownSt", 1300 },      { "WakeBoardingNG", "SealNG", 400 },
            { "CutZoraRide", "ZoraCut", 700 },             { "WeaponEquipNG", "EquipNone", 900, ActionKind::Upper },
            { "LookAroundAttention", "LookLock", 2900, ActionKind::Soft },
            { "SheikPadLookPictureOff", "PadPictureOff", 800, ActionKind::Soft },
            /* Deel 3 : onderaan van de ladder af, ladder vastpakken. Dan effecten die op Link zelf lopen (NoteEffects). */
            { "LadderDownEd", "LadderDownEd", 500 },       { "LadderUpReadySt", "LadderSt", 500 },
            { "#Fire", "Chemical_Fire", 2600, ActionKind::Effect }, { "#Shock", "Chemical_Electricity", 2600, ActionKind::Effect },
            { "#Wet", "Chemical_Wet", 2600, ActionKind::Effect },   { "#Breath", "Breath", 2600, ActionKind::Effect },
            /* V1.2 : slag naar links in het zadel (geen reeks van de speler : StepCut kiest de kant). */
            { "#RideCutLeft", "CutS1", 700, ActionKind::RideCut },
        };
        constexpr int ActionCount = sizeof(Actions) / sizeof(Actions[0]);
        static_assert(std::string_view(Actions[ActBowCharge - 1].m_Player) == "BowCharge"
            && std::string_view(Actions[ActBowShoot - 1].m_Player) == "BowShoot"
            && std::string_view(Actions[ActThrow - 1].m_Player) == "GrabThrow"
            && std::string_view(Actions[ActPutDown - 1].m_Player) == "GrabPut");
        static_assert(std::string_view(Actions[ActEat - 1].m_Player) == "#Eat"
            && std::string_view(Actions[ActBikeJump - 1].m_Player) == "JumpHorseRide"
            && std::string_view(Actions[ActRideOnL - 1].m_Player) == "#RideOnL"
            && std::string_view(Actions[ActBikeOnU - 1].m_Player) == "#BikeOnU"
            && std::string_view(Actions[ActRideOffL - 1].m_Player) == "#RideOffL"
            && std::string_view(Actions[ActBikeOffR - 1].m_Player) == "#BikeOffR"
            && std::string_view(Actions[ActRideJump - 1].m_Player) == "#RideJump"
            && std::string_view(Actions[ActRideReady - 1].m_Player) == "JumpWaitHorseRide"
            && std::string_view(Actions[ActRideDead - 1].m_Player) == "HorseDead"
            && std::string_view(Actions[ActBrake - 1].m_Player) == "Brake" && std::string_view(Actions[ActTurn - 1].m_Player) == "Turn"
            && std::string_view(Actions[ActStepLand - 1].m_Player) == "StepLand"
            && std::string_view(Actions[ActClimbJump - 1].m_Player) == "ClimbJump" && std::string_view(Actions[ActHitUpper - 1].m_Player) == "DamageSUpper"
            && std::string_view(Actions[ActHitSneak - 1].m_Player) == "SquatDamage" && std::string_view(Actions[ActWallDash - 1].m_Player) == "WallDashSt"
            && std::string_view(Actions[ActGlideOn - 1].m_Player) == "ParaEquipOn" && std::string_view(Actions[ActReload - 1].m_Player) == "BowReload"
            && std::string_view(Actions[ActRush - 1].m_Player) == "CutJustRush"
            && std::string_view(Actions[ActRoll - 1].m_Player) == "FrontRoll" && std::string_view(Actions[ActJump - 1].m_Player) == "Jump" && std::string_view(Actions[ActDamageMid - 1].m_Player) == "DamageM");
        static_assert(ActionCount < HoldCode && std::string_view(Actions[ActLand - 1].m_Player) == "Land"
            && std::string_view(Actions[ActShock - 1].m_Player) == "DamageShock" && ActFxFirst - 1 + coop::champion_fx::WatchedCount < ActionCount
            && std::string_view(Actions[ActRideCut - 1].m_Player) == "CutHorseRide" && std::string_view(Actions[ActRideCutJump - 1].m_Player) == "CutJumpHorseRide"
            && std::string_view(Actions[ActToss - 1].m_Player) == "WeaponThrow" && std::string_view(Actions[ActEquipOn - 1].m_Player) == "WeaponEquipOn"
            && std::string_view(Actions[ActEquipOff - 1].m_Player) == "WeaponEquipOff" && std::string_view(Actions[ActCutLand - 1].m_Player) == "CutJumpLand"
            && std::string_view(Actions[ActRideCutLeft - 1].m_Player) == "#RideCutLeft" && ActionCount < ActRideAim && ActRideAimLast < HoldCode
            && std::string_view(Actions[ActUnfreeze - 1].m_Player) == "FreezeBreak" && std::string_view(Actions[ActClimbSlip - 1].m_Player) == "ClimbSlip"
            && std::string_view(Actions[ActStair - 1].m_Player) == "Stair"
            && [] {
                for (int i = 0; i < coop::champion_fx::WatchedCount; i++)
                    if (std::string_view(Actions[ActFxFirst - 1 + i].m_Puppet) != coop::champion_fx::Watched[i])
                        return false;
                return true;
            }());

        /* Boog, runes en gooien zitten bij Link in sleuf 1 of 2 ; de eerste codes horen bij sleuf 0 (anders dubbel). */
        constexpr bool ActionInSlot(int index, int slot) {
            return slot == 0 || (slot <= 2 && (index == 7 || index == 8 || index == 27 || index == 28 || index >= ActThrow - 1));
        }

        /* Reeksen die er bijna net zo uitzien als een actie die er al is : ook een oudere module toont ze dan. */
        struct Alias { const char* m_Player; std::uint8_t m_Code; };
        constexpr Alias Aliases[] = {
            { "LadderToClimb", ActClimbJump }, { "ClimbNG", ActWallDash }, { "CutAfterJumpSt", ActStep },
            { "RideonHorseJump", ActJump },    { "WakeBoardCrash", ActDamageMid }, { "RideonWaitZora", ActRideOnL },
            { "CutJumpLandHorseRide", ActCutLand },
        };

        /* Slag in het zadel die nog op zijn kant wacht (StepCut) : beeld waarop hij begon + 1, 0 = geen. */
        std::atomic<std::uint32_t> s_CutFrame { 0 };
        bool SideMatters(int index) { return std::strcmp(Actions[index].m_Player, "CutHorseRide") == 0 || std::strcmp(Actions[index].m_Player, "CutChargeHorseRide") == 0; }

        void NoteAction(const char* name, int slot) {
            static std::atomic<std::uint32_t> s_LastFrame[ActionCount] = {};
            for (int a = 0; a < ActionCount; a++) {
                if (!ActionInSlot(a, slot) || std::strcmp(name, Actions[a].m_Player) != 0)
                    continue;
                /* Zelfde reeks in twee sleuven tegelijk : een keer melden. */
                const std::uint32_t frame = s_Frames.load(std::memory_order_relaxed);
                const std::uint32_t last = s_LastFrame[a].exchange(frame, std::memory_order_relaxed);
                if (ActionInSlot(a, 1) && last != 0 && frame - last < 3)
                    return;
                if (SideMatters(a)) {
                    s_CutFrame.store(frame + 1, std::memory_order_release);
                    return;
                }
                /* Van een paard springen is dezelfde reeks als van de motor ; hier rijdt hij nog. */
                NoteLocalAction(a + 1 == ActBikeJump && s_Ride == Horse ? ActRideJump : static_cast<std::uint8_t>(a + 1));
                return;
            }
            for (const Alias& alias : Aliases)
                if (slot == 0 && std::strcmp(name, alias.m_Player) == 0)
                    NoteLocalAction(alias.m_Code);
        }

        /*
         * Meetregel. Plain : gewoon staan, lopen of rijden, en losse delen (benen of bovenlijf) van iets dat de pop al als geheel
         * toont. Nearly : de pop laat iets zien dat erop lijkt. Al het andere dat nergens in de tabellen staat, mist.
         */
        constexpr const char* Plain[] = {
            "Wait", "Move", "Dash", "WaitUpper", "MoveUpper", "WaitAttentionUpper", "MoveAttentionUpper", "SquatWaitUpper", "SquatMoveUpper",
            "CutChargeMoveLower", "StepLower", "StepLandLower", "CutJumpEd", "GrabStand", "HorseWaitUpper",
            "HorseBowEndUpper", "AimHorseLowerF", "AimHorseLowerB", "AimHorseLowerBtoF", "AimHorseLowerTurnF", "AimHorseLowerTurnB",
            "AimHorseLowerWaitB", "DemoWait", "DemoMove", "DemoWaitAttention", "CutChargeWaitHorseRide", "SkinColor", "SitDownSt", "SitDownEd",
        };
        constexpr const char* Nearly[] = {
            "DeadRagdoll", "SlippingDownLand", "MotorcycleBack",
        };

        bool PuppetShows(const char* n) {
            for (const Action& a : Actions)
                if (std::strcmp(n, a.m_Player) == 0)
                    return true;
            for (const Alias& a : Aliases)
                if (std::strcmp(n, a.m_Player) == 0)
                    return true;
            for (const char* p : Plain)
                if (std::strcmp(n, p) == 0)
                    return true;
            return ShownFor(n) != Ground || Classify(n) != Ground || RideClass(n) != Ride::Keep;
        }

        constexpr std::uint32_t MissingRing = 32;
        constexpr int MissingSlot = 100; /* eigen vak in FirstTime */
        std::atomic_flag s_MissingLock = ATOMIC_FLAG_INIT;
        char s_Missing[MissingRing][48] = {};
        std::uint32_t s_MissingIn = 0, s_MissingOut = 0;

        /* Alleen bij de eerste keer dat een reeks in deze sleuf start (het zoeken hieronder is dan geen last). */
        void NoteMissing(const char* name) {
            for (const char* n : Nearly)
                if (std::strcmp(name, n) == 0) {
                    if (FirstTime(name, MissingSlot))
                        Logging.Log("[botw-coop] animatie benaderd door de pop: %s", name);
                    return;
                }
            if (PuppetShows(name) || !FirstTime(name, MissingSlot))
                return;
            Logging.Log("[botw-coop] animatie zonder pop: %s", name);
            /* Niet eindeloos wachten : de netwerkdraad kan hem net hebben. Dan mist er een meetregel, meer niet. */
            for (int tries = 0; s_MissingLock.test_and_set(std::memory_order_acquire); tries++)
                if (tries >= 10000)
                    return;
            if (s_MissingIn - s_MissingOut < MissingRing) {
                char (&to)[48] = s_Missing[s_MissingIn++ % MissingRing];
                std::size_t i = 0;
                for (; i < sizeof(to) - 1 && name[i] != '\0'; i++) {
                    const char c = name[i]; /* demo's hebben een streepje in hun naam ; de relay laat alleen letters, cijfers en _ door */
                    to[i] = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ? c : '_';
                }
                to[i] = '\0';
            }
            s_MissingLock.clear(std::memory_order_release);
        }

        /*
         * Wapen of boog in de hand (LocalHold) : uit de reeksen, want de matrix van een opgeborgen wapen is die van de schede.
         * Trekken met ZR is de boog. Klimmen, zwemmen, dragen en de Slate bergen alles op.
         */
        enum class Drawn : std::uint8_t { None, Melee, Bow };
        std::atomic<Drawn> s_Drawn { Drawn::None };
        std::atomic<std::uint8_t> s_HoldSeen { HoldNone };

        void NoteDrawn(const char* n) {
            static constexpr const char* Stowed[] = { "WeaponEquipOff", "WeaponThrow", "SurfingOn", "Dead", "ItemCommonReady", "ItemBombReady",
                                                      "ItemScopeReady", "ItemMagneCatchStart", "GrabUp", "GrabReady" };
            static constexpr const char* StowedPrefix[] = { "Climb", "Swim", "Ladder", "Parashawl", "SheikPad" };
            if (std::strcmp(n, "WeaponEquipOn") == 0) {
                s_Drawn = coop::clock::NowMs() - coop::pvp::g_BowHeldMs.load(std::memory_order_relaxed) < 500 ? Drawn::Bow : Drawn::Melee;
            } else if (std::strcmp(n, "BowCharge") == 0 || std::strcmp(n, "BowShoot") == 0 || std::strcmp(n, "BowReload") == 0) {
                s_Drawn = Drawn::Bow;
            } else if ((StartsWith(n, "Cut") && std::strcmp(n, "CutShieldRide") != 0) || std::strcmp(n, "WeaponThrowCharge") == 0) {
                s_Drawn = Drawn::Melee;
            } else {
                for (const char* s : Stowed)
                    if (std::strcmp(n, s) == 0)
                        s_Drawn = Drawn::None;
                for (const char* s : StowedPrefix)
                    if (StartsWith(n, s))
                        s_Drawn = Drawn::None;
            }
        }

        /*
         * Op- of afstappen loopt : de reeks zegt niet aan welke kant, de heup van Link wel. Links plek is bij het opstappen meteen
         * die van het zadel (de Sheikah Slate hing dan 1,2 m lager, sessie 22-12-2026) en blijft daar bij het afstappen tot
         * beeld 17 (clips Horse_Rideon_* en Horse_Dismount_*). Tot de kant bekend is blijft de stand zoals hij was.
         */
        enum class Step : std::uint8_t { None, On, OnAbove, Off };
        std::atomic<Step> s_Step { Step::None };
        std::atomic<std::uint32_t> s_StepFrame { 0 };

        void BeginStep(Step step) {
            s_StepFrame.store(s_Frames.load(std::memory_order_relaxed), std::memory_order_relaxed);
            s_Step.store(step, std::memory_order_release);
        }

        void StepRide(std::uintptr_t player, const coop::game::PlayerState& st) {
            const Step step = s_Step.load(std::memory_order_acquire);
            if (step == Step::None)
                return;
            static coop::game::Bone s_Hip;
            const std::uint32_t age = s_Frames.load(std::memory_order_relaxed) - s_StepFrame.load(std::memory_order_relaxed);
            float hip[12] = {};
            const bool known = age >= 2 && player != 0 && coop::game::ReadBone(player, "Skl_Root", s_Hip, hip);
            std::uint8_t code = 0;
            bool bike = s_Ride == Bike || s_Ride == Wheelie;
            if (step == Step::Off) {
                if (known)
                    code = coop::puppet_pose::RideOffCode(hip[3], hip[7], bike);
                if (code == 0 && age >= 8)
                    code = bike ? ActBikeOffL : ActRideOffL;
            } else if (age >= 2) {
                bike = coop::game::FindActor("GameROMMotorcycle", st.m_Pos, 2.5f) != 0;
                if (step == Step::OnAbove)
                    code = bike ? ActBikeOnU : ActRideOnU;
                else if (known)
                    code = coop::puppet_pose::RideOnCode(hip[3], hip[11], bike);
                if (code == 0 && age >= 4)
                    code = bike ? ActBikeOnL : ActRideOnL;
            }
            if (code == 0)
                return;
            Step expected = step;
            if (!s_Step.compare_exchange_strong(expected, Step::None))
                return; /* intussen begon er al iets anders */
            s_Ride = step == Step::Off ? Ground : bike ? Bike : Horse;
            s_Local.store(s_Ride, std::memory_order_relaxed);
            NoteLocalAction(code);
            static int s_Logs = 0;
            if (s_Logs++ < 60)
                Logging.Log("[botw-coop] lokale animatie : %s %s (code %u, na %u beelden, heup %.2f %.2f %.2f)", step == Step::Off ? "stapt af van" : "stapt op",
                    bike ? "de motor" : "het paard", code, age, static_cast<double>(hip[3]), static_cast<double>(hip[7]), static_cast<double>(hip[11]));
        }

        /* Slag in het zadel : links en rechts heten hetzelfde, de hand van Link zegt het (puppet_pose.hpp, RideCutSide). */
        void StepCut(std::uintptr_t player) {
            std::uint32_t began = s_CutFrame.load(std::memory_order_acquire);
            if (began == 0)
                return;
            static coop::game::Bone s_Hand;
            const std::uint32_t age = s_Frames.load(std::memory_order_relaxed) - (began - 1);
            float hand[12] = {};
            if (player != 0 && age >= 2)
                coop::game::ReadBone(player, "Weapon_R", s_Hand, hand);
            const int side = coop::puppet_pose::RideCutSide(hand[3], age);
            if (side == 0 || !s_CutFrame.compare_exchange_strong(began, 0))
                return;
            const auto way = coop::puppet_pose::RideCutWay(s_Ride == Horse, side > 0, g_LocalMelee.load(std::memory_order_relaxed), hand[7], hand[11]);
            if (way != coop::puppet_pose::CutWay::Straight) /* eerst de hoogte : de laatste actie blijft de slag zelf (weapons.cpp) */
                NoteLocalAction(static_cast<std::uint8_t>(ActRideAim + static_cast<int>(way) - 1));
            NoteLocalAction(side > 0 ? ActRideCutLeft : ActRideCut);
            static int s_Logs = 0;
            if (s_Logs++ < 40)
                Logging.Log("[botw-coop] lokale animatie : slaat rijdend naar %s, hoogte %d (na %u beelden, hand %.2f %.2f %.2f)", side > 0 ? "links" : "rechts",
                    static_cast<int>(way), age, static_cast<double>(hand[3]), static_cast<double>(hand[7]), static_cast<double>(hand[11]));
        }

        std::atomic<std::uint32_t> s_GuardLogs { 0 };

        /* Brandt Link, staat er stroom op, druipt hij of is zijn adem te zien : om de anderhalve seconde melden zolang het duurt.
           Een oudere module kent deze codes niet en slaat ze over. */
        void NoteEffects(std::uintptr_t actor) {
            static std::uint64_t s_Sent[coop::champion_fx::WatchedCount] = {};
            const std::uint64_t now = coop::clock::NowMs();
            for (int i = 0; i < coop::champion_fx::WatchedCount; i++) {
                const bool seen = coop::champion_fx::LocalRuns(i), burns = i == 0 && actor != 0 && coop::game::GetActorBurning(actor) == 1;
                if ((!seen && !burns) || now - s_Sent[i] < 1500)
                    continue;
                static int s_Logs = 0;
                if (now - s_Sent[i] > 5000 && s_Logs++ < 40)
                    Logging.Log("[botw-coop] lokale animatie : %s op Link (effect %d, chemie %d)", coop::champion_fx::Watched[i], seen, burns);
                s_Sent[i] = now;
                static_assert(coop::champion_fx::WatchedCount <= 8);
                g_LocalEffects.fetch_or(static_cast<std::uint8_t>(1u << i), std::memory_order_relaxed);
            }
        }

        /*
         * De enige plek die een reeks in een sleuf zet (1.9.0, vijf aanroepers) : StartSequence (main+0x149f318), maar ook de start op
         * naam in alle passende sleuven (main+0x149f9f8) en het gelijktrekken van sleuven (main+0x149fec8). Die twee zag de hook
         * hieronder niet (proef 23-12-2026 : "Wait" kwam een beeld later terug zonder start). Aanvraag : +0x10 naam, +0x18 sleuf.
         */
        constexpr std::uintptr_t ApplySequence = 0x149f050;

        HOOK_DEFINE_TRAMPOLINE(ApplySequenceHook) {
            static void Callback(std::uintptr_t list, std::uintptr_t request) {
                if (const auto until = g_KeepIdleOutUntil.load(std::memory_order_relaxed); until != 0 && list != 0
                    && list == s_PlayerList.load(std::memory_order_relaxed) && Read<std::int32_t>(request + 0x18) <= 1) {
                    const char* const name = Read<const char*>(request + 0x10);
                    if (name != nullptr && std::strcmp(name, "Wait") == 0 && coop::clock::NowMs() < until) {
                        g_IdleKeptOut.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                    if (name == nullptr || !StartsWith(name, "Talk")) /* het gebaar zelf, in een andere sleuf gelijkgetrokken */
                        g_KeepIdleOutUntil.store(0, std::memory_order_relaxed); /* lopen, slaan, springen : meteen loslaten */
                }
                Orig(list, request);
            }
        };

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
                if (slot >= 3 && list != 0 && list == s_PlayerList.load(std::memory_order_relaxed) && name != nullptr && name->m_Str != nullptr) {
                    NoteWeather(name->m_Str);
                    if (slot == 3 && StartsWith(name->m_Str, "FaceRandom"))
                        NoteAction(name->m_Str, 0);
                }
                if (slot >= BodySlots && list != 0 && list == s_PlayerList.load(std::memory_order_relaxed) && name != nullptr
                    && name->m_Str != nullptr && IsCall(name->m_Str) && FirstTime(name->m_Str, slot))
                    Logging.Log("[botw-coop] lokale animatie : fluiten \"%s\" in sleuf %d, bank %d", name->m_Str, slot, bank);
                if (slot == 0 && list != 0 && list == s_PlayerList.load(std::memory_order_relaxed) && name != nullptr
                    && name->m_Str != nullptr) {
                    char buf[48];
                    std::size_t i = 0;
                    for (; i < sizeof(buf) - 1 && name->m_Str[i] != '\0'; i++)
                        buf[i] = name->m_Str[i];
                    buf[i] = '\0';
                    NoteDrawn(buf);
                    NoteAction(buf, 0);
                    std::uint8_t c = Classify(buf);
                    const Ride ride = RideClass(buf);
                    if (ride != Ride::Keep || c != Ground)
                        s_Step = Step::None;
                    switch (ride) {
                        case Ride::On: BeginStep(std::strcmp(buf, "RideonAboveHorse") == 0 ? Step::OnAbove : Step::On); break;
                        case Ride::Off:
                            if (s_Ride != Ground)
                                BeginStep(Step::Off);
                            break;
                        case Ride::Horse: s_Ride = Horse; break;
                        case Ride::Bike: s_Ride = Bike; break;
                        case Ride::Wheelie: s_Ride = Wheelie; break;
                        case Ride::Exit: s_Ride = Ground; break;
                        default:
                            if (c != Ground)
                                s_Ride = Ground; /* klimmen, zwemmen, zweven... : van het voertuig af */
                            else if (s_Ride == Wheelie)
                                s_Ride = Bike; /* slaan of richten : de reeks van de wheelie is weg */
                            break;
                    }
                    if (s_Ride != Ground)
                        c = s_Ride;
                    s_Local.store(c, std::memory_order_relaxed);
                    if (FirstTime(buf, 0)) {
                        Logging.Log("[botw-coop] lokale animatie : reeks \"%s\" (sleuf 0) -> status %u, getoond %u", buf, c, ShownFor(buf));
                        NoteMissing(buf);
                    }
                } else if ((slot == 1 || slot == 2) && list != 0 && list == s_PlayerList.load(std::memory_order_relaxed)
                           && name != nullptr && name->m_Str != nullptr) {
                    NoteDrawn(name->m_Str);
                    NoteAction(name->m_Str, slot);
                    if (FirstTime(name->m_Str, slot)) {
                        Logging.Log("[botw-coop] lokale animatie : reeks \"%s\" (sleuf %d, bank %d) -> getoond %u", name->m_Str, slot,
                            bank, ShownFor(name->m_Str));
                        NoteMissing(name->m_Str);
                    }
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
        ApplySequenceHook::InstallAtOffset(ApplySequence);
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
            s_Step = Step::None;
            s_CutFrame = 0;
            /* Zwemt of klimt hij al : die reeks begint niet nog eens, dan bleef de pop rechtop staan tot de volgende. */
            s_Local.store(Classify(RunningSequence(list, 0, 0)), std::memory_order_relaxed);
            s_Drawn = Drawn::None;
        }
        StepRide(actor, st);
        StepCut(actor);
        s_PlayerList.store(list, std::memory_order_relaxed);
        UpdateShown(actor, list, st);
        const std::uint8_t shown = Shown();
        if (const std::uint8_t old = s_ShownSent.exchange(shown, std::memory_order_relaxed); old != shown) {
            static int s_ShownLogs[Count] = {}; /* per stand, dan komt elke stand in het log */
            if (s_ShownLogs[shown]++ < 6)
                Logging.Log("[botw-coop] lokale animatie : pop toont status %u (was %u)", shown, old);
        }
        if (const std::uint8_t hold = LocalHold(), old = s_HoldSeen.exchange(hold, std::memory_order_relaxed); old != hold) {
            static int s_HoldLogs[HoldCount] = {};
            if (s_HoldLogs[hold]++ < 6)
                Logging.Log("[botw-coop] lokale animatie : in de hand %u (was %u)", hold, old);
        }
        coop::champion_fx::SetLocalActor(actor);
        if (s_Frames.load(std::memory_order_relaxed) % 15 == 0)
            NoteEffects(actor);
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
        auto c = s_Local.load(std::memory_order_relaxed);
        /* Surfen ook herkennen als het spel de reeks niet in sleuf 0 zet. */
        if (const auto shown = s_Shown.load(std::memory_order_relaxed); c == Ground && (shown == Surf || shown == SurfAir))
            c = Surf;
        return (c == Ground || c == Sneak) && g_LocalGuard.load(std::memory_order_relaxed) && g_LocalShield.load(std::memory_order_relaxed) ? Guard : c;
    }

    std::uint8_t Shown() {
        const auto base = Local(), extra = s_Shown.load(std::memory_order_relaxed);
        if (extra == Ground || extra == Surf || extra == Glide)
            return base;
        if (extra == Aim && s_OnZora.load(std::memory_order_relaxed))
            return ZoraRide; /* boog op de rug van de Zora : LocalHold zegt dat hij richt */
        if (extra == Waterfall || extra == SandSeal)
            return base == Horse || base == Bike || base == Wheelie ? base : extra;
        switch (base) {
            case Ground:
                return extra;
            case Guard:
                return extra == Lock || extra == Hurt || extra == Unsteady || extra == MoveUnsteady ? base : extra; /* het schild blijft omhoog */
            case Sneak:
                return extra == Aim ? static_cast<std::uint8_t>(SneakAim)
                    : extra == Whistle ? static_cast<std::uint8_t>(SneakWhistle) : extra == Lock ? base : extra;
            case Fall:
                return extra == Aim || extra == Carry || extra == CarryBomb || extra == CarryBarrel || extra == CarryPot ? extra : base;
            case Surf:
                return extra == SurfAir ? extra : base;
            default:
                return base; /* rijden, klimmen, zwemmen, zweven */
        }
    }

    std::uint8_t LocalHold() {
        const auto base = Local(), extra = s_Shown.load(std::memory_order_relaxed);
        if (extra == Aim && s_OnZora.load(std::memory_order_relaxed))
            return HoldRideAim;
        if (base == Horse || base == Bike || base == Wheelie) {
            if (extra == Aim || extra == Whistle || extra == ThrowAim)
                return extra == Aim ? HoldRideAim : extra == Whistle ? HoldRideWhistle : HoldRideThrow;
            if (const auto does = s_RideDoes.load(std::memory_order_relaxed); does != HoldNone && (base == Bike || does == HoldRideCharge))
                return does;
        } else if (base == Fall && extra != Aim && s_Rolls.load(std::memory_order_relaxed)) {
            return HoldRoll;
        } else if (extra == Aim && base == Surf) {
            return s_InAir.load(std::memory_order_relaxed) ? HoldAirAim : HoldSurfAim;
        } else if (extra == Aim && (base == Fall || s_InAir.load(std::memory_order_relaxed))) {
            return HoldAirAim;
        }
        const Drawn drawn = s_Drawn;
        return drawn == Drawn::Bow ? static_cast<std::uint8_t>(HoldBow)
            : drawn == Drawn::Melee ? g_LocalMelee.load(std::memory_order_relaxed) : static_cast<std::uint8_t>(HoldNone);
    }

    void NoteLocalAction(std::uint8_t code) {
        static std::atomic_flag s_Lock = ATOMIC_FLAG_INIT; /* reeksen kunnen op verschillende draden van het spel starten */
        while (s_Lock.test_and_set(std::memory_order_acquire)) { }
        const auto n = g_LocalActions.load(std::memory_order_relaxed);
        g_LocalRing[n % ActionRing].store(code, std::memory_order_relaxed);
        g_LocalAction.store(code, std::memory_order_relaxed);
        g_LocalActions.store(n + 1, std::memory_order_release);
        s_Lock.clear(std::memory_order_release);
    }

    void NoteLocalSequence(const char* name) { NoteAction(name, 0); }

    bool NextMissing(char (&out)[48]) {
        if (s_MissingLock.test_and_set(std::memory_order_acquire))
            return false; /* bezet : de volgende ronde */
        const bool any = s_MissingIn != s_MissingOut;
        if (any)
            std::memcpy(out, s_Missing[s_MissingOut++ % MissingRing], sizeof(out));
        s_MissingLock.clear(std::memory_order_release);
        return any;
    }

    void NotePartnerMissing(const char* name) {
        if (FirstTime(name, MissingSlot + 1))
            Logging.Log("[botw-coop] animatie zonder pop: %s (bij de partner)", name);
    }

    const char* RunningOn(std::uintptr_t actor, int slot) {
        const auto list = actor != 0 ? Read<std::uintptr_t>(actor + Actor_ASList) : 0;
        return Plausible(list) ? RunningSequence(list, slot, 0) : "";
    }

    ActionKind KindOfAction(std::uint8_t code) {
        return code == 0 || code > ActionCount ? ActionKind::Whole : Actions[code - 1].m_Kind;
    }

    const char* ActionSequence(std::uint8_t code, int& holdMs) {
        if (code == 0 || code > ActionCount)
            return nullptr;
        holdMs = Actions[code - 1].m_HoldMs;
        return Actions[code - 1].m_Puppet;
    }

}
