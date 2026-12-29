#include "cutscene.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene_rules.hpp"
#include "dialogue.hpp"
#include "minigame_signs.hpp"
#include "flags.hpp"
#include "game.hpp"
#include "notify.hpp"
#include "saves.hpp"
#include "players.hpp"
#include "session.hpp"
#include "status.hpp"
#include "warp.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <cmath>
#include <cstdio>
#include <cstring>
#include "net_probe.hpp"

using coop::config::Tr;

/* Meldingen worden bewust afgekapt (balk van max. 46 tekens). */
#pragma GCC diagnostic ignored "-Wformat-truncation"

namespace coop::cutscene {

    namespace {
        /*
         * BOTW 1.9.0, mesure sur notre image de main (2026-11-15, NOTES 5.58), d'apres la decompilation
         * zeldaret/botw (1.5.0) : TimeMgr::callBloodMoonDemo fait
         * evt::Manager::instance()->callEvent(evt::Metadata("Demo011_0")).
         * En 1.9.0 (fonction main+0x1425c5c, seule reference a la chaine « Demo011_0 ») :
         *  - instance de evt::Manager lue a main+0x1e3a638 ;
         *  - evt::Metadata(event, entry_point, type) a main+0x11126b8 (x2 = x1, x3 = "") ;
         *  - evt::Manager::callEvent(mgr, &metadata, actor = 0, x = 0) a main+0x110d500 ;
         *  - destructeur de Metadata a main+0x11128b4 ; la fonction reserve 0x180 octets de pile
         *    (Metadata : 0x158 octets dans la decompilation).
         * Les deux fonctions publiques (0x110d500, 0x110d590 : 9 et 19 appels) appellent toutes deux
         * main+0x110d1b8(mgr, demande, &code), qui lit la Metadata a demande+0x38, le nom de
         * l'evenement par Metadata+0x30 (mEventName.mStringTop, compare a « Demo ») et le point
         * d'entree par Metadata+0x88 (mEntryPointName.mStringTop).
         */
        constexpr std::uintptr_t EventRequest = 0x110d1b8;
        constexpr std::uintptr_t ManagerInstance = 0x1e3a638;
        constexpr std::uintptr_t MetadataCtor = 0x11126b8;
        constexpr std::uintptr_t CallEvent = 0x110d500;
        constexpr std::uintptr_t MetadataDtor = 0x11128b4;
        constexpr std::uintptr_t Request_Metadata = 0x38;
        constexpr std::uintptr_t Metadata_EventName = 0x30;
        constexpr std::uintptr_t Metadata_EntryName = 0x88;
        constexpr std::size_t MetadataSize = 0x180; /* reserve comme la fonction du jeu */
        /* evt::Manager::hasActiveEvent (main+0x110df98) : ldr x8, [x0, #0x1d2b8] ; cmp x8, #0 ; cset w0, ne. */
        constexpr std::uintptr_t Manager_ActiveEvent = 0x1d2b8;

        /* De EventTag-AI (main+0x11662e0) geeft haar acteur mee op verzoek+0x48 en wacht daarna op bericht 0x3c (« klaar »).
           Demo_SendSignal {SignalType 0, Value True} roept main+0x120f8a0(acteur) aan. main+0x110d590 vergelijkt de code met
           0x1f4 : dan verandert hij niets aan de manager. */
        constexpr std::uintptr_t Request_Actor = 0x48;
        constexpr std::uintptr_t SignalOn = 0x120f8a0;
        constexpr std::uintptr_t SetActorMessage = 0x1522cc8;
        constexpr int MessageEventDone = 0x3c, CodeNoManagerChange = 0x1f4;
        constexpr float CampChestRadius = 60.0f;

        std::atomic<std::uint64_t> s_OwnChangeMs { 0 }, s_PartnerChangeMs { 0 };
        /* Kist van een kamp dat de partner afmaakte : opendoen op de spelthread (OnFrame). */
        std::atomic<std::uintptr_t> s_CampTag { 0 };

        /* Dernier evenement accepte (journal du masquage du partenaire). */
        char s_LastEvent[48] = {};
        std::atomic_flag s_LastEventLock = ATOMIC_FLAG_INIT;

        /* Rejeu en cours (fil du jeu) : le crochet ne renvoie pas cette cinematique au partenaire. */
        std::atomic<bool> s_Replaying { false };
        std::atomic_flag s_PushLock = ATOMIC_FLAG_INIT;
        std::atomic<std::uint32_t> s_Logs { 0 };

        /* Elke gebeurtenis met dezelfde uitkomst hooguit 4 keer in het logboek : een gebeurtenis die elk beeld geweigerd wordt
           (sessie 22-12 : 63 keer SDemo_D-6) maakte het logboek anders na 80 regels blind. */
        bool LogEvent(const char* event, const char* entry, bool ok) {
            static std::atomic<std::uint32_t> s_Seen[256] = {};
            std::uint32_t h = ok ? 2166136261u : 2166136262u;
            for (const char* s : { event, entry })
                for (; *s != '\0'; s++)
                    h = (h ^ static_cast<std::uint8_t>(*s)) * 16777619u;
            return s_Seen[(h ^ (h >> 16)) % 256].fetch_add(1, std::memory_order_relaxed) < 4
                && s_Logs.fetch_add(1, std::memory_order_relaxed) < 600;
        }
        std::uint32_t s_Played = 0, s_Announced = 0;
#ifdef COOP_REMOTE_PAD
        std::atomic<bool> s_ToolDemo { false };
#endif

        std::uintptr_t Base() { return exl::util::GetMainModuleInfo().m_Total.m_Start; }

        /* Copie bornee d'une chaine du jeu (nom d'evenement), vide si illisible ou non imprimable. */
        bool CopyName(std::uintptr_t ptr, char (&out)[48]) {
            out[0] = '\0';
            if (ptr == 0 || !coop::game::CanReadMemory(ptr, 1))
                return false;
            std::size_t i = 0;
            for (; i < sizeof(out) - 1; i++) {
                if (!coop::game::CanReadMemory(ptr + i, 1))
                    break;
                const char c = *reinterpret_cast<const char*>(ptr + i);
                if (c == '\0')
                    break;
                if (c <= ' ' || c > '~') {
                    out[0] = '\0';
                    return false;
                }
                out[i] = c;
            }
            out[i] = '\0';
            return i > 0;
        }

        /*
         * Cinematiques qui ne doivent pas etre rejouees : Demo011_0 (lune de sang) arrive deja dans les
         * deux mondes, l'heure et le minuteur etant partages (NOTES 5.21).
         */
        bool Excluded(const char* event) {
            return std::strcmp(event, "Demo011_0") == 0;
        }

        /*
         * Evenements que chaque jeu demande de lui-meme (essai cs1 : Demo025_0 a l'entree en jeu, Demo318_0
         * environ 2 min apres, chez les deux joueurs) : on ne les rejoue pas en double.
         *  - rien n'est annonce pendant les 30 premieres secondes en jeu (evenements du chargement) ;
         *  - une cinematique recue n'est pas rejouee si le jeu local a demande la meme dans les 2 minutes,
         *    et le rejeu attend 1,5 s pour laisser le jeu local la demander de lui-meme.
         * Durees choisies, pas mesurees.
         */
        constexpr std::uint64_t LateWindowMs = 600000; /* zo lang geleden kan een filmpje begonnen zijn dat nu pas zijn vlag zet */
        constexpr std::uint64_t SettleMs = 30000, RecentMs = 120000, ReplayDelayMs = 1500;
        struct Recent {
            char m_Event[48];
            std::uint64_t m_Ms;
        };
        Recent s_Recent[16] = {};
        int s_RecentNext = 0;
        std::atomic_flag s_RecentLock = ATOMIC_FLAG_INIT;
        std::atomic<std::uint64_t> s_InGameSinceMs { 0 };

        void RememberLocal(const char* event) {
            while (s_RecentLock.test_and_set(std::memory_order_acquire)) { }
            Recent& r = s_Recent[s_RecentNext];
            s_RecentNext = (s_RecentNext + 1) % 16;
            std::snprintf(r.m_Event, sizeof(r.m_Event), "%s", event);
            r.m_Ms = coop::clock::NowMs();
            s_RecentLock.clear(std::memory_order_release);
        }

        bool PlayedLocallySince(const char* event, std::uint64_t sinceMs) {
            bool found = false;
            while (s_RecentLock.test_and_set(std::memory_order_acquire)) { }
            for (const Recent& r : s_Recent)
                if (r.m_Ms >= sinceMs && r.m_Ms != 0 && std::strcmp(r.m_Event, event) == 0)
                    found = true;
            s_RecentLock.clear(std::memory_order_release);
            return found;
        }

        /* Cinematiques recues, en attente de rejeu. */
        struct Pending {
            Demo m_Demo;
            std::uint64_t m_DueMs = 0;
            std::uint64_t m_QueuedMs = 0;     /* reception (pour « deja jouee ici entre-temps ») */
            std::uint64_t m_WaitUntilMs = 0;  /* tot dan wachten we op een rustig moment */
            char m_Stage[64] = {};            /* waar de partner toen was */
            bool m_HaveSpot = false;          /* buitenwereld : de plek erbij, voor als hij intussen verder is */
            float m_Spot[3] = {};
            const char* m_Reason = nullptr;   /* waarom hij wacht (logboek) */
            std::uint32_t m_SaveLoads = 0;    /* een andere save geladen : niet meer terug */
            bool m_HaveFrom = false;          /* Link ging ervoor naar de partner : hierna terug naar m_From */
            float m_From[3] = {};
            std::uint64_t m_JoinUntilMs = 0;  /* on rejoint le partenaire : limite d'attente */
        };
        constexpr std::uint64_t JoinWaitMs = 60000;
        Pending s_Pending[8] = {};

        /* Na het filmpje terug naar de plek waar Link was. */
        struct GoBack {
            bool m_Active = false, m_Seen = false;
            float m_Pos[3] = {};
            std::uint32_t m_SaveLoads = 0;
            std::uint64_t m_Ms = 0; /* begin, daarna einde van het filmpje */
        };
        GoBack s_GoBack;
        constexpr std::uint64_t EventStartMs = 10000, EventEndMs = 2000, NextFilmMs = 30000;

        void StartGoBack(const Pending& p, std::uint64_t now) {
            if (!p.m_HaveFrom)
                return;
            s_GoBack = {};
            s_GoBack.m_Active = true;
            std::memcpy(s_GoBack.m_Pos, p.m_From, sizeof(s_GoBack.m_Pos));
            s_GoBack.m_SaveLoads = p.m_SaveLoads;
            s_GoBack.m_Ms = now;
        }

        void FollowGoBack(bool ready, std::uint64_t now) {
            if (!s_GoBack.m_Active)
                return;
            if (coop::saves::ReadEvents().m_Loaded != s_GoBack.m_SaveLoads) {
                s_GoBack = {};
                return;
            }
            if (!ready || IsEventActive()) {
                s_GoBack.m_Seen = true;
                s_GoBack.m_Ms = now;
                return;
            }
            if (now - s_GoBack.m_Ms < (s_GoBack.m_Seen ? EventEndMs : EventStartMs))
                return;
            /* Staat er nog een filmpje klaar, dan daarna pas terug ; niet als dat zelf nog lang moet wachten. */
            for (const Pending& p : s_Pending)
                if (p.m_DueMs != 0 && now - s_GoBack.m_Ms < NextFilmMs)
                    return;
            s_GoBack.m_Active = false;
            coop::warp::RequestReturn(s_GoBack.m_Pos);
        }

        int Flag(const char* name) {
            const int v = coop::flags::Query(coop::flags::Crc32(name));
            return v < 0 ? -1 : v & 1;
        }

        /* Kan een filmpje hier niet spelen, terwijl de wereld zonder zijn vlag niet klopt : dan toch die vlag. */
        void SkipFilm(const char* event) {
            if (const LateFilm* film = FindLateFilm(event); film != nullptr && film->m_World)
                Logging.Log("[botw-coop] cutscene : %s speelt hier niet, de wereld krijgt het gevolg wel : %s", event,
                    coop::flags::MarkFilmSeen(event) ? "goed" : "GEWEIGERD");
        }

        /* Het spel zet IsPlayed_<gebeurtenis> aan het einde ervan (gemeten 24-12-2026) ; die vlaggen worden niet gedeeld. */
        bool SeenHere(const char* event) {
            char name[64];
            std::snprintf(name, sizeof(name), "IsPlayed_%s", event);
            return Flag(name) == 1 && !coop::flags::WasMarkedForPartner(coop::flags::Crc32(name));
        }

        /* entry : ClearRemainsWind, ...Water, ...Fire, ...Electric. */
        bool BossReady(const char* entry) {
            constexpr std::size_t Prefix = sizeof("ClearRemains") - 1;
            const char* beast = std::strlen(entry) > Prefix ? entry + Prefix : "";
            char name[4][48];
            std::snprintf(name[0], sizeof(name[0]), "Access_AllTerminal%s", beast);
            std::snprintf(name[1], sizeof(name[1]), "Clear_Remains%s", beast);
            std::snprintf(name[2], sizeof(name[2]), "Appear_PGanon%s", beast);
            std::snprintf(name[3], sizeof(name[3]), "Die_PGanon%s", beast);
            return BossPlayable(Flag(name[0]), Flag(name[1]), Flag(name[2]), Flag(name[3]));
        }

        /* Mag een binnengekomen filmpje hier spelen ; nullptr : ja. */
        const char* RefuseIncoming(const Demo& d) {
            const Link link = LinkFor(d.m_Event, d.m_Entry);
            if (link.m_Kind == LinkKind::Boss)
                return BossReady(d.m_Entry) ? nullptr : "de terminal kan hier nu niets";
            if (link.m_Kind != LinkKind::First && !coop::config::IsSharedCutscene(d.m_Event))
                return "geen filmpje van de lijst";
#ifdef COOP_REMOTE_PAD
            if (coop::config::g_CutsceneAgain)
                return nullptr;
#endif
            return SeenHere(d.m_Event) ? "hier al eerder gezien" : nullptr;
        }

        /* Zonder zweefdoek blijft Link op het Grote Plateau, ook voor een filmpje. */
        bool MayTravel(const float* spot) {
            char stage[64];
            const int glider = coop::flags::Query(coop::flags::Crc32("IsGet_PlayerStole2"));
            if ((glider >= 0 && (glider & 1) != 0) || !coop::game::ReadStageKey(stage) || std::strcmp(stage, "MainField") != 0)
                return true;
            if (spot != nullptr)
                return OnGreatPlateau(spot[0], spot[1], spot[2]);
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            return coop::session::g_Remote.Snapshot(prev, last, updates)
                && OnGreatPlateau(last.m_Mtx[3], last.m_Mtx[7], last.m_Mtx[11]);
        }

        const char* WhyNotNow(bool ready) {
            const std::uint8_t state = coop::anim_state::Local();
            const bool foot = state == coop::anim_state::Ground || state == coop::anim_state::Guard || state == coop::anim_state::Sneak;
            const bool event = ready && IsEventActive(), menu = ready && (coop::game::PauseReasons() & coop::game::PauseMenu) != 0;
            return NotNow(ready, coop::status::g_LocalLife.load() == 0, event, menu, foot, ready && !event && !menu && foot && EnemyNear());
        }

        /*
         * Kort camera-moment door een daad van de partner : niet spelen, wel het gevolg (signaal, dus kist of deur) geven en
         * de EventTag vertellen dat het klaar is. Alleen weigeren kan niet : hij vraagt het dan elk beeld opnieuw en de kist
         * blijft op slot. False : gewoon laten spelen.
         */
        bool SkipShortCamera(const Demo& d, std::uintptr_t request, int* code) {
            const ShortCamera kind = ShortCameraFor(d.m_Event, d.m_Entry);
            if (kind == ShortCamera::None || code == nullptr || !coop::config::g_Cutscene
                || !CausedByPartner(s_OwnChangeMs.load(std::memory_order_relaxed), s_PartnerChangeMs.load(std::memory_order_relaxed),
                                    coop::clock::NowMs())
                || !coop::game::CanReadMemory(request + Request_Actor, 8))
                return false;
            const auto tag = *reinterpret_cast<const std::uintptr_t*>(request + Request_Actor);
            const char* name = tag != 0 && coop::game::CanReadMemory(tag, 8) ? coop::game::GetActorName(tag) : nullptr;
            if (name == nullptr || std::strcmp(name, "EventTag") != 0)
                return false;
            const auto base = Base();
            if (kind != ShortCamera::CameraOnly)
                reinterpret_cast<void (*)(std::uintptr_t)>(base + SignalOn)(tag);
            if (kind == ShortCamera::CampChest)
                s_CampTag.store(tag, std::memory_order_release);
            reinterpret_cast<void (*)(std::uintptr_t, int, bool)>(base + SetActorMessage)(tag, MessageEventDone, true);
            *code = CodeNoManagerChange;
            Logging.Log("[botw-coop] cutscene : %s / %s overgeslagen, de partner deed dit%s", d.m_Event, d.m_Entry,
                kind == ShortCamera::CampChest ? " ; de kist gaat hier van slot"
                    : kind == ShortCamera::Signal ? " ; het gevolg (signaal) is hier gegeven" : "");
            return true;
        }

        /* Zelfde reeks als in het filmpje, zodat de kist er ook open uitziet. */
        void UnlockCampChest() {
            const auto tag = s_CampTag.exchange(0, std::memory_order_acq_rel);
            if (tag == 0 || !coop::game::IsActorListed(tag))
                return;
            float pos[3];
            coop::game::GetActorPos(tag, pos);
            const auto chest = coop::game::FindActor("TBox_Field_Enemy", pos, CampChestRadius);
            const bool shown = chest != 0 && coop::game::PlayActorSequence(chest, "Unlock");
            Logging.Log("[botw-coop] cutscene : kist van het kamp %s", chest == 0 ? "niet geladen" : shown ? "van slot getoond" : "gevonden, reeks geweigerd");
        }

        HOOK_DEFINE_TRAMPOLINE(EventRequestHook) {
            static bool Callback(std::uintptr_t mgr, std::uintptr_t request, int* code) {
                Demo d;
                std::uintptr_t meta = 0;
                if (request != 0 && coop::game::CanReadMemory(request + Request_Metadata, 8))
                    meta = *reinterpret_cast<const std::uintptr_t*>(request + Request_Metadata);
                bool named = false;
                if (meta != 0 && coop::game::CanReadMemory(meta + Metadata_EntryName, 8)) {
                    named = CopyName(*reinterpret_cast<const std::uintptr_t*>(meta + Metadata_EventName), d.m_Event);
                    CopyName(*reinterpret_cast<const std::uintptr_t*>(meta + Metadata_EntryName), d.m_Entry);
                }
                /* Bord en spelleider van een minigame : weigeren zoals het spel zelf doet als het nu niet kan. */
                if (named && coop::minigame_signs::Refuse(coop::game::CanReadMemory(request + Request_Actor, 8)
                        ? *reinterpret_cast<const std::uintptr_t*>(request + Request_Actor) : 0, d.m_Event, d.m_Entry))
                    return false;
                const bool replay = s_Replaying.load(std::memory_order_acquire);
                if (named && !replay && SkipShortCamera(d, request, code))
                    return true;
                const bool ok = Orig(mgr, request, code);
                if (named && ok) {
                    while (s_LastEventLock.test_and_set(std::memory_order_acquire)) { }
                    std::memcpy(s_LastEvent, d.m_Event, sizeof(s_LastEvent));
                    s_LastEventLock.clear(std::memory_order_release);
                }
                const bool log = named && LogEvent(d.m_Event, d.m_Entry, ok);
                if (log)
                    Logging.Log("[botw-coop] gebeurtenis gevraagd : %s / %s -> %s%s", d.m_Event, d.m_Entry[0] ? d.m_Entry : "-",
                        ok ? "geaccepteerd" : "geweigerd", replay ? " (herhaling)" : "");
                if (named)
                    coop::dialogue::OnLocalEvent(d.m_Event, d.m_Entry, ok, replay);
                bool tool = false;
#ifdef COOP_REMOTE_PAD
                tool = s_ToolDemo.exchange(false);
#endif
                const bool demo = ok && named && std::strncmp(d.m_Event, "Demo", 4) == 0;
                if (demo && !replay)
                    RememberLocal(d.m_Event);
                /* Filmpje in een andere gebeurtenis : dat filmpje melden, niet die gebeurtenis. */
                const Link link = demo ? LinkFor(d.m_Event, d.m_Entry) : Link {};
                bool linked = link.m_Kind == LinkKind::First || (link.m_Kind == LinkKind::Boss && BossReady(d.m_Entry));
                if (link.m_Kind == LinkKind::Inner) {
                    char inner[sizeof(d.m_Event)] = {};
                    link.m_Play.copy(inner, sizeof(inner) - 1);
                    if (!SeenHere(inner)) {
                        linked = true;
                        if (!replay)
                            RememberLocal(inner);
                        std::memcpy(d.m_Event, inner, sizeof(inner));
                        std::memcpy(d.m_Entry, inner, sizeof(inner));
                    }
                }
                if (demo && IsLocalQuestCutscene(d.m_Event)) {
                    Logging.Log("[botw-coop] cutscene : %s / %s geaccepteerd voor de lokale quest", d.m_Event, d.m_Entry);
                    return ok;
                }
                const auto since = s_InGameSinceMs.load(std::memory_order_relaxed);
                const bool settled = since != 0 && coop::clock::NowMs() - since >= SettleMs;
                /* Een gekoppeld filmpje (LinkFor) vraagt het spel nooit bij het laden : dat mag meteen, ook vlak na een reis
                   (24-12-2026 : Medoh 2 s na aankomst). */
                /* Seules les vraies cinematiques (liste tiree du jeu) sont partagees : un Game Over (Demo006_0)
                   rejoue chez l'autre lui donnait un Game Over (essai co2). */
                const bool shared = demo && (linked || coop::config::IsSharedCutscene(d.m_Event)) && !Excluded(d.m_Event);
                if (demo && !replay && !tool && log && ((!settled && !linked) || !shared))
                    Logging.Log("[botw-coop] cutscene : %s niet aangekondigd (%s)", d.m_Event,
                        !shared ? "spelgebeurtenis, geen tussenfilm uit de lijst" : "laden of net in het spel");
                if (demo && !replay && coop::config::g_Cutscene && (tool || ((settled || linked) && shared))) {
                    d.m_Ms = coop::clock::NowMs();
                    while (s_PushLock.test_and_set(std::memory_order_acquire)) { }
                    const bool pushed = g_Outgoing.Push(d);
                    s_PushLock.clear(std::memory_order_release);
                    Logging.Log("[botw-coop] cutscene : %s / %s %s", d.m_Event, d.m_Entry, pushed ? "gemeld aan de partner" : "niet gemeld (wachtrij vol)");
                }
                return ok;
            }
        };

        /* Distance au partenaire (positions recues), -1 s'il n'est pas en jeu. */
        int PartnerDistance() {
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            coop::game::PlayerState st;
            if (!coop::session::g_Remote.Snapshot(prev, last, updates) || !coop::game::ReadPlayer(st))
                return -1;
            if (coop::clock::NowMs() - last.m_TimeMs > 3000)
                return -1;
            const float dx = last.m_Mtx[3] - st.m_Pos[0], dy = last.m_Mtx[7] - st.m_Pos[1], dz = last.m_Mtx[11] - st.m_Pos[2];
            return static_cast<int>(std::sqrt(dx * dx + dy * dy + dz * dz));
        }

        /* Hoe ver staat de partner van deze plek ; -1 : niet te zien. */
        float PartnerFrom(const float (&spot)[3]) {
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            if (!coop::session::g_Remote.Snapshot(prev, last, updates))
                return -1.0f;
            const float dx = last.m_Mtx[3] - spot[0], dy = last.m_Mtx[7] - spot[1], dz = last.m_Mtx[11] - spot[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        int SpotDistance(const float (&spot)[3]) {
            coop::game::PlayerState st;
            if (!coop::game::ReadPlayer(st))
                return -1;
            const float dx = spot[0] - st.m_Pos[0], dy = spot[1] - st.m_Pos[1], dz = spot[2] - st.m_Pos[2];
            return static_cast<int>(std::sqrt(dx * dx + dy * dy + dz * dz));
        }

        /* Demande la cinematique au jeu local, comme le fait TimeMgr::callBloodMoonDemo. */
        bool PlayLocally(const char* event, const char* entry, bool replay) {
            const auto base = Base();
            std::uintptr_t mgr = 0;
            if (!coop::game::CanReadMemory(base + ManagerInstance, 8))
                return false;
            mgr = *reinterpret_cast<const std::uintptr_t*>(base + ManagerInstance);
            if (mgr == 0)
                return false;
            alignas(16) static std::uint8_t meta[MetadataSize];
            std::memset(meta, 0, sizeof(meta));
            using Ctor = void (*)(void*, const char*, const char*, const char*);
            using Call = bool (*)(std::uintptr_t, void*, std::uintptr_t, std::uintptr_t);
            using Dtor = void (*)(void*);
            reinterpret_cast<Ctor>(base + MetadataCtor)(meta, event, entry[0] ? entry : event, "");
            s_Replaying.store(replay, std::memory_order_release);
            const bool ok = reinterpret_cast<Call>(base + CallEvent)(mgr, meta, 0, 0);
            s_Replaying.store(false, std::memory_order_release);
            reinterpret_cast<Dtor>(base + MetadataDtor)(meta);
            return ok;
        }
    }

    void Install() {
        EventRequestHook::InstallAtOffset(EventRequest);
        Logging.Log("[botw-coop] cutscenes : hook geplaatst op main+0x%lx", EventRequest);
    }

    bool PlayedLocallySinceMs(const char* event, std::uint64_t sinceMs) {
        return PlayedLocallySince(event, sinceMs);
    }

    bool IsPending(const char* event) {
        for (const Pending& p : s_Pending)
            if (p.m_DueMs != 0 && std::strcmp(p.m_Demo.m_Event, event) == 0)
                return true;
        return false;
    }

    void OnFlagSet(std::uint32_t hash) {
        for (const LateFilm& film : LateFilms) {
            char name[64];
            std::snprintf(name, sizeof(name), "IsPlayed_%s", film.m_Event.data());
            if (coop::flags::Crc32(name) != hash)
                continue;
            const auto now = coop::clock::NowMs();
            if (!coop::config::g_Cutscene || PlayedLocallySince(film.m_Event.data(), now > LateWindowMs ? now - LateWindowMs : 0))
                return; /* al gemeld toen het begon, of het was een herhaling van de partner */
            RememberLocal(film.m_Event.data());
            Demo d;
            film.m_Event.copy(d.m_Event, sizeof(d.m_Event) - 1);
            film.m_Event.copy(d.m_Entry, sizeof(d.m_Entry) - 1);
            d.m_Ms = now;
            while (s_PushLock.test_and_set(std::memory_order_acquire)) { }
            const bool pushed = g_Outgoing.Push(d);
            s_PushLock.clear(std::memory_order_release);
            Logging.Log("[botw-coop] cutscene : %s hier net gezien, %s", d.m_Event, pushed ? "gemeld aan de partner" : "niet gemeld (wachtrij vol)");
            return;
        }
    }

    void NoteWorldChange(bool byPartner) {
        (byPartner ? s_PartnerChangeMs : s_OwnChangeMs).store(coop::clock::NowMs(), std::memory_order_relaxed);
    }

    bool IsEventActive() {
        if (!coop::game::IsSupported())
            return false;
        const auto base = Base();
        if (!coop::game::CanReadMemory(base + ManagerInstance, 8))
            return false;
        const auto mgr = *reinterpret_cast<const std::uintptr_t*>(base + ManagerInstance);
        if (mgr == 0 || !coop::game::CanReadMemory(mgr + Manager_ActiveEvent, 8))
            return false;
        return *reinterpret_cast<const std::uintptr_t*>(mgr + Manager_ActiveEvent) != 0;
    }

    void LastEventName(char (&out)[48]) {
        while (s_LastEventLock.test_and_set(std::memory_order_acquire)) { }
        std::memcpy(out, s_LastEvent, sizeof(out));
        s_LastEventLock.clear(std::memory_order_release);
        out[sizeof(out) - 1] = '\0';
    }

    bool EnemyNear() {
        struct Search { float m_Pos[3]; bool m_Found; } search {};
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st))
            return false;
        std::memcpy(search.m_Pos, st.m_Pos, sizeof(search.m_Pos));
        coop::game::ForEachListedActor([](const coop::game::ActorInfo& info, void* user) {
            auto& s = *static_cast<Search*>(user);
            if (info.m_Name == nullptr || std::strncmp(info.m_Name, "Enemy_", 6) != 0)
                return false;
            const float dx = info.m_Pos[0] - s.m_Pos[0], dy = info.m_Pos[1] - s.m_Pos[1], dz = info.m_Pos[2] - s.m_Pos[2];
            if (dx * dx + dy * dy + dz * dz > FightRadiusM * FightRadiusM)
                return false;
            int life = 0, maxLife = 0;
            std::uintptr_t ptr = 0;
            s.m_Found = coop::game::GetEnemyLife(info.m_Actor, life, maxLife, ptr) && life > 0;
            return s.m_Found;
        }, &search);
        return search.m_Found;
    }

    Shared Together() {
        if (!IsEventActive())
            return Shared::None;
        char event[48];
        LastEventName(event);
        return std::strcmp(event, "Demo007_1") == 0 ? Shared::Fire : std::strcmp(event, "Demo001_0") == 0 ? Shared::Cook : Shared::None;
    }

    void OnFrame() {
        const bool ready = coop::game::IsWorldReady();
        if (ready)
            UnlockCampChest();
        else
            s_CampTag.store(0, std::memory_order_relaxed);
        const auto now = coop::clock::NowMs();
        if (!ready)
            s_InGameSinceMs.store(0, std::memory_order_relaxed);
        else if (s_InGameSinceMs.load(std::memory_order_relaxed) == 0)
            s_InGameSinceMs.store(now, std::memory_order_relaxed);

        /* Reception : mise en attente (rejeu differe), ou abandon si deja jouee ici. */
        Demo in;
        while (g_Incoming.Pop(in)) {
            if (!coop::config::g_Cutscene)
                continue;
            if (IsLocalQuestCutscene(in.m_Event)) {
                Logging.Log("[botw-coop] cutscene van J%d : %s genegeerd (lokale quest)", in.m_From, in.m_Event);
                continue;
            }
            if (const char* no = RefuseIncoming(in); no != nullptr) {
                Logging.Log("[botw-coop] cutscene van J%d : %s / %s genegeerd (%s)", in.m_From, in.m_Event, in.m_Entry, no);
                continue;
            }
            if (PlayedLocallySince(in.m_Event, now > RecentMs ? now - RecentMs : 0)) {
                Logging.Log("[botw-coop] cutscene van J%d : %s hier al gespeeld, geen herhaling", in.m_From, in.m_Event);
                continue;
            }
            /* Deze filmpjes horen allemaal buiten ; in een heiligdom gestart bleef Link in een zwart beeld onder de kaart hangen (test 28-12-2026). */
            if (char stage[64] = {}; FindLateFilm(in.m_Event) != nullptr && in.m_From == coop::session::g_Remote.Id()
                && coop::session::g_Remote.RemoteStage(stage) && std::strcmp(stage, "MainField") != 0) {
                Logging.Log("[botw-coop] cutscene van J%d : %s genegeerd (de partner is niet buiten)", in.m_From, in.m_Event);
                continue;
            }
            for (Pending& p : s_Pending)
                if (p.m_DueMs == 0) {
                    p.m_Demo = in;
                    p.m_DueMs = now + ReplayDelayMs;
                    p.m_WaitUntilMs = now + QuietWaitMs;
                    if (!coop::session::g_Remote.RemoteStage(p.m_Stage))
                        p.m_Stage[0] = '\0';
                    p.m_HaveSpot = in.m_From == coop::session::g_Remote.Id() && std::strcmp(p.m_Stage, "MainField") == 0 && coop::warp::PartnerGround(p.m_Spot);
                    break;
                }
        }

        for (Pending& p : s_Pending) {
            if (p.m_DueMs == 0 || now < p.m_DueMs)
                continue;
            if (p.m_QueuedMs == 0)
                p.m_QueuedMs = p.m_DueMs - ReplayDelayMs;
            const std::uint64_t queuedMs = p.m_QueuedMs;
            const bool joining = p.m_JoinUntilMs != 0;
            if (ready && coop::warp::IsMovingLink()) {
                p.m_DueMs = now + 500;  /* Link hangt misschien boven grond die nog laadt */
                continue;
            }
            if (!ready && now < p.m_WaitUntilMs) {
                p.m_DueMs = now + 500; /* laden : even wachten */
                continue;
            }
            /* Kwam het bericht tijdens het laden of in een schrijn, dan geldt de plek van de partner zodra wij in dezelfde
               kaart zijn als hij toen (en hij er nog is). */
            char here[64], there[64];
            if (p.m_Demo.m_Scope.m_PeerTrack == 0 && p.m_Stage[0] != '\0' && coop::game::ReadStageKey(here)
                && std::strcmp(here, p.m_Stage) == 0 && coop::session::g_Remote.RemoteStage(there) && std::strcmp(there, p.m_Stage) == 0)
                p.m_Demo.m_Scope = coop::session::g_Remote.ScopeInStage(coop::game::ReadLoadedStage());
            const bool moving = coop::warp::IsBusy();
            /* Hij ging ondertussen een Divine Beast of schrijn in, is weg of is niet meer onze maat (3 of 4 spelers) : dan spelen wij het op
               de plek waar hij toen stond. */
            const bool mate = p.m_Demo.m_From == coop::session::g_Remote.Id();
            const bool left = p.m_HaveSpot && ready && (!mate || !coop::session::g_Remote.RemoteStage(there)
                || std::strcmp(there, p.m_Stage) != 0 || PartnerFrom(p.m_Spot) > SpotRangeM); /* of hij liep er zelf al ver vandaan */
            const bool atSpot = left && coop::game::ReadStageKey(here) && std::strcmp(here, p.m_Stage) == 0;
            if (!(joining && moving) && !PlayedLocallySince(p.m_Demo.m_Event, queuedMs)
                && (mate || left)) {
                const bool elsewhere = p.m_Demo.m_Scope.m_PeerTrack == 0 && p.m_Stage[0] != '\0'
                    && coop::session::g_Remote.RemoteStage(there) && std::strcmp(there, p.m_Stage) == 0;
                const char* why = WhyNotNow(ready);
                if (why == nullptr && moving)
                    why = "andere teleport of terugreis bezig";
                if (why == nullptr && (elsewhere || (left && !atSpot)))
                    why = "andere kaart dan de partner";
                if (why != nullptr && now >= p.m_WaitUntilMs) {
                    Logging.Log("[botw-coop] cutscene van J%d : %s te lang gewacht (%s) : alleen banner", p.m_Demo.m_From, p.m_Demo.m_Event, why);
                    char msg[96];
                    std::snprintf(msg, sizeof(msg), Tr("%s kijkt een filmpje", "%s is watching a cutscene"),
                        coop::net_probe::Name(p.m_Demo.m_From).c);
                    coop::notify::Post(msg, coop::notify::TagExtra);
                    s_Announced++;
                    SkipFilm(p.m_Demo.m_Event);
                    StartGoBack(p, now);
                    p = Pending {};
                    continue;
                }
                if (why != nullptr) {
                    if (why != p.m_Reason)
                        Logging.Log("[botw-coop] cutscene van J%d : %s wacht (%s)", p.m_Demo.m_From, p.m_Demo.m_Event, why);
                    p.m_Reason = why;
                    p.m_DueMs = now + 500;
                    continue;
                }
            }
            const Demo d = p.m_Demo;
            p.m_DueMs = 0;
            if (!ready && !joining) {
                p = Pending {};
                continue;
            }
            if (PlayedLocallySince(d.m_Event, queuedMs)) {
                Logging.Log("[botw-coop] cutscene van J%d : %s ondertussen hier door het spel gevraagd, geen herhaling", d.m_From, d.m_Event);
                StartGoBack(p, now);
                p = Pending {};
                continue;
            }
            const auto scope = ready ? coop::session::g_Remote.ScopeInStage(coop::game::ReadLoadedStage())
                                     : coop::session::SpatialScope {};
            const bool canReplay = atSpot || (d.m_From == coop::session::g_Remote.Id()
                && CanReplayForVisit(d.m_Scope.Matches(scope), d.m_Scope.m_PeerTrack, scope.m_PeerTrack, joining));
            if ((!mate && !atSpot) ||
                (ready && d.m_Scope.m_PeerTrack != 0 && !canReplay && (!joining || !coop::warp::IsBusy()))) {
                Logging.Log("[botw-coop] cutscene van J%d : %s vervalt (de partner is weg of in een andere kaart)", d.m_From, d.m_Event);
                if (coop::players::Info who; d.m_From != coop::session::g_Remote.Id() && coop::players::Many()
                        && coop::players::g_Table.Find(d.m_From, who)) { /* de server gaf hem niet als maat : dan toch zeggen */
                    char told[96];
                    std::snprintf(told, sizeof(told), Tr("%s kijkt een filmpje", "%s is watching a cutscene"), coop::net_probe::Name(d.m_From).c);
                    coop::notify::Post(told, coop::notify::TagExtra);
                }
                SkipFilm(d.m_Event);
                StartGoBack(p, now);
                p = Pending {};
                continue;
            }
            const int dist = atSpot ? SpotDistance(p.m_Spot) : canReplay ? PartnerDistance() : -1;
            char msg[96];
            const bool near = dist >= 0 && dist <= (atSpot ? static_cast<int>(SpotRangeM) : coop::config::g_CutsceneRangeM);
            const bool localEvent = ready && IsEventActive();
            /*
             * Partenaire trop loin : on le rejoint (teleportation jusqu'a 250 m, voyage du jeu au-dela),
             * puis on rejoue la cinematique a l'arrivee ; au plus 60 s d'attente (choix).
             * Sans pose dans la carte locale, seul le bandeau est affiche. Un voyage
             * deja lance peut cependant rendre la pose indisponible pendant le chargement.
             */
            const bool mayTravel = joining || near || MayTravel(atSpot ? p.m_Spot : nullptr);
            if (!mayTravel)
                Logging.Log("[botw-coop] cutscene van J%d : %s, partner buiten het Grote Plateau en wij zonder zweefdoek", d.m_From, d.m_Event);
            if (!near && mayTravel && coop::config::g_CutsceneTeleport && (joining || (!localEvent && dist >= 0))) {
                if (!joining) {
                    p.m_JoinUntilMs = now + JoinWaitMs;
                    p.m_SaveLoads = coop::saves::ReadEvents().m_Loaded;
                    coop::game::PlayerState st;
                    char stage[64];
                    if (s_GoBack.m_Active) {
                        std::memcpy(p.m_From, s_GoBack.m_Pos, sizeof(p.m_From)); /* tweede filmpje : nog steeds de eerste plek */
                        p.m_HaveFrom = true;
                    } else if (coop::game::ReadPlayer(st) && coop::game::ReadStageKey(stage) && std::strcmp(stage, "MainField") == 0) {
                        std::memcpy(p.m_From, st.m_Pos, sizeof(p.m_From));
                        p.m_HaveFrom = true;
                    }
                    p.m_DueMs = now + 1000;
                    if (atSpot)
                        coop::warp::RequestReturn(p.m_Spot, "naar de plek van het filmpje");
                    else
                        coop::warp::RequestJoinPartner(JoinWaitMs);
                    Logging.Log("[botw-coop] cutscene van J%d : %s, %s op %d m : we gaan erheen voor we hem spelen", d.m_From, d.m_Event,
                        atSpot ? "de plek van toen" : "partner", dist);
                    std::snprintf(msg, sizeof(msg), Tr("Filmpje van %s: je reist erheen", "Cutscene of %s: traveling there"), coop::net_probe::Name(d.m_From).c);
                    coop::notify::Post(msg);
                    continue;
                }
                if (now < p.m_JoinUntilMs && coop::warp::IsBusy()) {
                    p.m_DueMs = now + 500; /* en route (voyage, chargement) : on attend */
                    continue;
                }
                if (now < p.m_JoinUntilMs && ready) {
                    /* Teleportation refusee (aucun point de voyage ne rapproche, essai co2) : bandeau tout de suite. */
                    Logging.Log("[botw-coop] cutscene van J%d : %s, kan de partner niet bereiken (%d m)", d.m_From, d.m_Event, dist);
                } else if (now < p.m_JoinUntilMs) {
                    p.m_DueMs = now + 500; /* chargement : on attend */
                    continue;
                } else {
                    Logging.Log("[botw-coop] cutscene van J%d : %s, partner nog steeds op %d m na 60 s : opgegeven", d.m_From, d.m_Event, dist);
                }
            }
            if (near && joining && now < p.m_JoinUntilMs + 30000 && coop::warp::IsBusy()) {
                p.m_DueMs = now + 500; /* arrivee de la teleportation pas encore finie */
                continue;
            }
            StartGoBack(p, now);
            p = Pending {};
            if (near && !localEvent) {
                const bool ok = PlayLocally(d.m_Event, d.m_Entry, true);
                if (ok)
                    RememberLocal(d.m_Event); /* van een derde speler niet nog een keer, en zijn IsPlayed-vlag is geen nieuws */
                else
                    SkipFilm(d.m_Event);
                s_Played++;
                Logging.Log("[botw-coop] cutscene van J%d : %s / %s hier herhaald (partner op %d m) -> %s, nr.%u", d.m_From, d.m_Event,
                    d.m_Entry, dist, ok ? "geaccepteerd" : "geweigerd", s_Played);
                if (!ok) {
                    std::snprintf(msg, sizeof(msg), Tr("%s kijkt een filmpje", "%s is watching a cutscene"), coop::net_probe::Name(d.m_From).c);
                    coop::notify::Post(msg, coop::notify::TagExtra);
                }
            } else {
                s_Announced++;
                SkipFilm(d.m_Event);
                Logging.Log("[botw-coop] cutscene van J%d : %s / %s, partner op %d m : alleen banner%s, nr.%u",
                    d.m_From, d.m_Event, d.m_Entry, dist, localEvent ? " (eigen gebeurtenis bezig)" : "", s_Announced);
                std::snprintf(msg, sizeof(msg), Tr("%s kijkt een filmpje", "%s is watching a cutscene"), coop::net_probe::Name(d.m_From).c);
                coop::notify::Post(msg, coop::notify::TagExtra);
            }
        }
        FollowGoBack(ready, now);
    }

#ifdef COOP_REMOTE_PAD
    void DebugPlayDemo() {
        s_ToolDemo.store(true);
#if defined(COOP_TEST_DEMO_EVENT) && defined(COOP_TEST_DEMO_ENTRY)
        /* -DCOOP_TEST_DEMO_EVENT=Demo044_0 -DCOOP_TEST_DEMO_ENTRY=ClearRemainsWind (sans guillemets : passes par le
           shell) : autre evenement, lance d'ordinaire par l'unite centrale de Vah Medoh (essai md3). */
#define COOP_DEMO_STR2(x) #x
#define COOP_DEMO_STR(x) COOP_DEMO_STR2(x)
        constexpr const char* Event = COOP_DEMO_STR(COOP_TEST_DEMO_EVENT);
        constexpr const char* Entry = COOP_DEMO_STR(COOP_TEST_DEMO_ENTRY);
#else
        constexpr const char* Event = "Demo011_0";
        constexpr const char* Entry = "Demo011_0";
#endif
        const bool ok = PlayLocally(Event, Entry, false);
        Logging.Log("[botw-coop] test cutscene : %s / %s gevraagd aan het lokale spel -> %s", Event, Entry, ok ? "geaccepteerd" : "geweigerd");
    }
#endif

}
