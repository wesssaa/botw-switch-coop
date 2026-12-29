#include "minigame.hpp"

#include "anim_state.hpp"
#include "clip_text.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "minigame_archery.hpp"
#include "minigame_bow.hpp"
#include "minigame_bounds.hpp"
#include "minigame_courses.hpp"
#include "minigame_glide.hpp"
#include "minigame_guard.hpp"
#include "minigame_lock.hpp"
#include "minigame_menu.hpp"
#include "minigame_ramp.hpp"
#include "minigame_rules.hpp"
#include "minigame_screen.hpp"
#include "minigame_shield.hpp"
#include "minigame_signs.hpp"
#include "minigame_sky.hpp"
#include "minigame_together.hpp"
#include "minigame_track.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "player_damage.hpp"
#include "players.hpp"
#include "saves.hpp"
#include "seqvalue.hpp"
#include "session.hpp"
#include "tpa.hpp"
#include "warmth.hpp"
#include "warp.hpp"
#include "warp_rules.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

/* Meldingen worden bewust afgekapt (balk van max. 46 tekens). */
#pragma GCC diagnostic ignored "-Wformat-truncation"

/* Zie minigame.hpp. De regels zelf staan in minigame_rules.hpp, de banen in minigame_courses.hpp. Nog niet in het spel gezien. */
namespace coop::minigame {

    namespace {
        using coop::config::Tr;
        using namespace coop::minigame_rules;
        namespace courses = coop::minigame_courses;
        namespace together = coop::minigame_together;

        constexpr Info Games[] = {
            { "surfbaan3", "Schildsurfen", "Shield surfing", 1, 4 },
            { "zweefbaan2", "Zweefrace", "Gliding race", 1, 4 },
            { "klimbaan1", "Klimrace", "Climbing race", 1, 4 },
            { "boogbaan1", "Boogschieten", "Archery", 1, 4 },
            { "surf1", "Schildsurfen", "Shield surfing", 1, 4 },
            { "surf3", "Schildsurfen: halfpipe", "Shield surfing: halfpipe", 1, 4 },
            { "glide1", "Zweefrace", "Gliding race", 1, 4 },
            { "climb1", "Klimrace", "Climbing race", 1, 4 },
            { minigame_archery::GameId, "Boogschieten", "Archery", 1, 4 },
        };
        constexpr int GameCount = static_cast<int>(sizeof(Games) / sizeof(Games[0]));
        static_assert(GameCount == courses::Count);

        constexpr std::uint64_t SaveLimitMs = 65000;   /* langer dan minigame_guard wacht, opslaat en dichtgaat */
        constexpr std::uint64_t BackLimitMs = 10000;   /* zo lang blijft "Naar checkpoint" staan als het nog niet kan */
        constexpr std::uint64_t InviteMs = 20000;
        constexpr std::uint64_t ReadMs = 5000;         /* zo lang minstens bij de start, om te lezen */
        constexpr std::uint64_t WaitMs = 120000;       /* zo lang wachten op wie er nog niet is */
        constexpr std::uint64_t TravelMs = 120000;     /* een reis met laadscherm */
        constexpr std::uint64_t TrackMs = 45000;       /* daarna, vanaf de aankomst : zo lang mag het begin van onze baan erover doen */
        constexpr std::uint64_t EventMs = 20000;       /* de baan staat er en het spel meldt zijn aankomst niet : dan toch verder */
        constexpr std::uint64_t LostMs = 6000;         /* zo lang mag hij van de baan zijn, dan is er iets mis */
        constexpr std::uint64_t LongMs = 30000;        /* zo lang wacht het aftellen op een lang genoeg stuk baan */
        constexpr std::uint64_t CountMs = 3000;        /* beeld 90 van het scherm van het spel */
        constexpr std::uint64_t GlideMs = 4000;        /* zo lang helpt de mod het zweefdoek open na het terugzetten in de lucht */
        constexpr std::uint64_t ResultMs = 8000;       /* zo lang staat de uitslag in beeld */
        constexpr std::uint64_t ChoiceMs = 30000;      /* daarna zonder keuze vanzelf terug */

        void Say(const char* text) { coop::notify::Post(text, coop::notify::TagMinigame); }
        bool MenuOpen() { return (coop::game::PauseReasons() & coop::game::PauseMenu) != 0; }

        std::atomic<State> s_State { State::Off };
        std::atomic<int> s_Index { -1 };
        std::atomic<bool> s_Hold { false };
        const char* s_Reason = "";

        const Course* s_Course = nullptr;
        bool s_Started = false;                        /* wij begonnen deze partij */
        bool s_Together = false;                       /* met een vraag aan de anderen, of op hun vraag */
        bool s_Ran = false;                            /* verder gekomen dan het opslaan */
        std::uint32_t s_Run = 0;
        int s_Round = 1;
        std::uint64_t s_Since = 0;                     /* begin van deze stand */
        std::uint32_t s_Loads = 0;                     /* saves::ReadEvents().m_Loaded van het begin */
        bool s_Vitals = false;

        Runner s_Runner;
        Party s_Party;
        together::Standing s_Standing;                 /* deze ronde */
        SeqValue<together::Go> s_GoIn;                 /* netwerkdraad naar speldraad : startmoment van de server */
        bool s_LastTold = false, s_EndTold = false;
        int s_Nos = 0;
        int s_NoIds[MaxOthers] = {};

        std::uint64_t s_Clock = 0, s_LastFrame = 0;    /* start van de klok, vorige beeld */
        std::uint32_t s_Ms = 0;
        std::uint32_t s_FromMs = 0;                    /* zijn tijd toen hij het laatst bij een poort was (gehaald, of teruggezet) */
        bool s_NoFloor = false;                        /* de baan voor hem ligt er nog niet : hij wacht bij de laatste poort, de klok staat stil */
        bool s_Done = false;
        bool s_Record = false;
        bool s_Shown = false;                          /* scherm van deze stand is getoond */
        int s_Tries = 0;
        bool s_WayTold = false;
        bool s_GearDone = false;                       /* boog of schild is er deze ronde ; zie Step */
        std::uint64_t s_GlideUntil = 0;
        struct Leg { float m_Pos[3] = {}; std::uint64_t m_Ms = 0; };
        Leg s_Leg;                                     /* begin van dit stuk, om de zweefsnelheid te meten */
        std::atomic<std::uint64_t> s_ResultUntil { 0 };   /* uitslag in beeld */
        std::uint64_t s_ChoiceAt = 0;                  /* nog eens of terug : gevraagd op, 0 : nog niet */
        std::atomic<int> s_Choice { 0 };               /* padlezing naar speldraad : 1 nog eens, -1 terug */
        struct RecordLine { char m_Text[64] = {}; };
        SeqValue<RecordLine> s_RecordLine;
        struct Look { bool m_On = false; float m_Yaw = 0.0f; int m_Left = 0; std::uint64_t m_At = 0; };
        Look s_Look;                                   /* Link en de camera de baan in laten kijken */
        struct Pulse {                                 /* speldraad naar pad : eerst even los, dan ingedrukt. Anders ziet het spel niets als hij hem al vasthoudt */
            std::atomic<std::uint64_t> m_From { 0 }, m_Until { 0 };
            void Set(std::uint64_t now, std::uint64_t ms) {
                m_From.store(now + 100, std::memory_order_relaxed);
                m_Until.store(now + 100 + ms, std::memory_order_release);
            }
            bool Down(std::uint64_t now) const { return now >= m_From.load(std::memory_order_relaxed) && now < m_Until.load(std::memory_order_acquire); }
            bool Loose(std::uint64_t now) const { return now < m_From.load(std::memory_order_relaxed); }
        };
        Pulse s_PressLook, s_PressDrop;                /* ZL : camera achter Link. B : de wand los */
        std::atomic<std::uint64_t> s_SteeredMs { 0 };  /* padlezing : de speler draaide zelf aan de camera */
        struct Put { bool m_Open = false; int m_Gate = -1, m_Tries = 0; float m_Pos[3] = {}; std::uint64_t m_At = 0; };
        Put s_Put;                                     /* Link moet nog op deze plek aankomen */
        std::uint64_t s_BackAt = 0;                    /* "Naar checkpoint" kon nog niet (het menu stond nog open) : sinds dan gevraagd */
        std::uint64_t s_OutSince = 0;                  /* buiten de baan (minigame_bounds) */
        std::uint64_t s_LegAt = 0, s_ArrivedAt = 0;    /* onderweg : begin van deze reis, en bij de grond onder de baan aangekomen */
        bool s_Again = false;                          /* de baan of de reis mislukte al een keer in deze ronde */
        bool s_Cover = false;                          /* laadscherm vasthouden tot hij op de baan staat */
        bool s_Loading = false;                        /* reis met laadscherm : Link kan pas bewegen (en neergezet worden) na Demo025_0 */
        std::uint64_t s_SteadyAt = 0, s_LoadedAt = 0, s_AskedAt = 0;
        std::uint64_t s_LostAt = 0;                    /* sinds dan staat hij niet op de baan, hoe vaak we hem ook neerzetten */
        bool s_Locked = false;                         /* minigame_lock : vanaf de startplek tot weer thuis */
        std::uint32_t s_Best[GameCount] = {};
        int s_BestPoints[GameCount] = {};              /* bij een spel om punten */
        int s_OldPoints = 0;                           /* beste van voor deze ronde */
        struct Board { std::uint32_t m_Version = 0; Best m_Best[GameCount]; };
        SeqValue<Board> s_BoardIn;                     /* netwerkdraad naar speldraad */
        Board s_Board;

        struct Ask {
            int m_Index = -1, m_From = 0;
            std::uint32_t m_Run = 0;
            std::uint64_t m_First = 0, m_Last = 0;
        };
        Ask s_Ask;
        std::uint64_t s_BusyMs[16] = {};               /* per speler : laatst gehoord dat hij in een minigame zit */
        std::uint32_t s_Refused = 0;                   /* partij waar wij nee op zeiden, of uit weggingen */

        /* ---- Netwerk : wat wij melden, en wat er binnenkomt ---- */

        SeqValue<Status> s_Out;
        struct Heard { int m_From = 0; Status m_Status; };
        constexpr std::uint32_t QueueSize = 32;
        Heard s_Queue[QueueSize];
        std::atomic<std::uint32_t> s_Head { 0 }, s_Tail { 0 };

        bool Shooting() { return s_Course != nullptr && s_Course->m_Way == Way::Shoot; }
        /* Gehaalde poorten, of punten. */
        int Score() { return Shooting() ? minigame_archery::Points() : s_Runner.Next(); }

        void Tell(Phase phase) {
            Status s;
            const int index = s_Index.load(std::memory_order_relaxed);
            if (phase != Phase::None && index >= 0) {
                std::snprintf(s.m_Game, sizeof(s.m_Game), "%s", Games[index].m_Id);
                s.m_Run = s_Run;
                s.m_Round = s_Round;
                s.m_Leader = s_Started;
                s.m_Phase = phase;
                s.m_Gate = Score();
                s.m_Ms = s_Ms;
            }
            s_Out.Store(s);
        }

        /* ---- Poorten ---- */

        struct GateActor {
            coop::game::ActorHandle m_Handle;
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0;
            int m_Gate = -1;
            std::uint64_t m_Since = 0;                 /* gevraagd op */
        };
        const char* s_TestLook = nullptr;              /* proef : ander uiterlijk voor de poorten */
        constexpr std::uint64_t GateMs = 10000;        /* zo lang wachten we op een poort, dan vragen we hem opnieuw */
        GateActor s_Gates[GateSlots];

        void RemoveGate(GateActor& g) {
            if (g.m_Actor != 0) {
                if (coop::game::IsActorListed(g.m_Actor) && coop::game::GetActorId(g.m_Actor) == g.m_Id)
                    coop::game::DeleteActor(g.m_Actor);
            } else if (g.m_Handle.m_Unit != 0)
                coop::game::CancelActorRequest(g.m_Handle);
            g = {};
        }

        void RemoveGates() {
            for (GateActor& g : s_Gates)
                RemoveGate(g);
        }

        /* Laden : het spel heeft zijn acteurs zelf al opgeruimd. */
        void ForgetGates() {
            for (GateActor& g : s_Gates) {
                if (g.m_Actor == 0 && g.m_Handle.m_Unit != 0)
                    coop::game::CancelActorRequest(g.m_Handle);
                g = {};
            }
        }

        /* true : er is dit beeld iets aangevraagd. */
        bool KeepGates() {
            const Course& c = *s_Course;
            const int next = s_Runner.Next();
            const GateRange range = GatesShown(c, next);
            const std::uint64_t now = coop::clock::NowMs();
            for (GateActor& g : s_Gates)
                if (g.m_Gate >= 0 && (g.m_Gate < range.m_First || g.m_Gate >= range.m_End))
                    RemoveGate(g);
            for (int k = 0; k < range.m_End - range.m_First; k++) {
                const int gate = GateOrder(range, next, k);
                GateActor& g = s_Gates[gate % GateSlots];
                /* Weggehaald door het spel, of nooit gekomen : opnieuw. */
                if (g.m_Gate == gate) {
                    const bool gone = g.m_Actor != 0 && !coop::game::IsSameActor(g.m_Actor, g.m_Id);
                    if (gone || (g.m_Actor == 0 && now - g.m_Since > GateMs)) {
                        Logging.Log("[botw-coop] minigame : poort %d %s, opnieuw gevraagd", gate + 1, gone ? "is weg" : "kwam niet");
                        RemoveGate(g);
                    }
                }
                const Gate& at = c.m_Gates[gate];
                const float lift = s_TestLook != nullptr ? 0.0f : c.m_Own != nullptr && gate == c.m_Count - 1 ? c.m_Own->m_FinishLift : c.m_GateLift;
                const float pos[3] = { at.m_Pos[0], at.m_Pos[1] + lift, at.m_Pos[2] };
                if (g.m_Gate != gate) {
                    RemoveGate(g);
                    g.m_Gate = gate;
                    g.m_Since = now;
                    const char* name = s_TestLook != nullptr ? s_TestLook : gate == c.m_Count - 1 ? c.m_FinishActor : c.m_GateActor;
                    if (!coop::game::RequestCreateActor(name, pos, g.m_Handle, true))
                        Logging.Log("[botw-coop] minigame : poort %d (%s) geweigerd door het spel", gate + 1, name);
                    return true;                       /* een per beeld */
                }
                if (g.m_Actor == 0 && coop::game::GetReadyActor(g.m_Handle) != 0) {
                    float mtx[12];
                    MatrixAt(pos, YawAt(c, gate), mtx);
                    g.m_Actor = coop::game::ReleaseAndWakeIceBlock(g.m_Handle, mtx);
                    g.m_Id = coop::game::GetActorId(g.m_Actor);
                    g.m_Handle = {};
                    Logging.Log("[botw-coop] minigame : poort %d van %d %s (%.1f %.1f %.1f, %.2f rad)", gate + 1, c.m_Count, g.m_Actor != 0 ? "staat" : "MISLUKT",
                        static_cast<double>(pos[0]), static_cast<double>(pos[1]), static_cast<double>(pos[2]), static_cast<double>(YawAt(c, gate)));
                }
            }
            return false;
        }

        /* Staan de eerstvolgende poorten er ? */
        bool GatesStand(int count) {
            const int next = s_Runner.Next();
            for (int gate = next; gate < next + count && gate < s_Course->m_Count; gate++)
                if (const GateActor& g = s_Gates[gate % GateSlots]; g.m_Gate != gate || g.m_Actor == 0)
                    return false;
            return true;
        }

        /* Poorten, vlaggen, speld en de regel bovenin. */
        void KeepCourse(const coop::game::PlayerState& st, bool racing) {
            const bool asked = KeepGates();
            minigame_track::OnFrame(*s_Course, s_Runner.Next(), st.m_Pos, racing, asked);
        }

        /* Alles van de vorige ronde uit beeld en uit de wereld. */
        void Clear() {
            RemoveGates();
            minigame_track::Remove();
            minigame_screen::HideTime();
            minigame_screen::HideOutcome();
            s_ResultUntil.store(0, std::memory_order_relaxed);
            if (s_ChoiceAt != 0)
                coop::tpa::AskGame(false);
            s_ChoiceAt = 0;
            s_Choice.store(0, std::memory_order_relaxed);
            s_Look = {};
            s_Put = {};
            s_BackAt = 0;
            s_OutSince = 0;
            coop::notify::Cancel(coop::notify::TagMinigame);
        }

        /* ---- Spullen, hartjes en stamina : pas als minigame_guard de gewone save heeft vastgelegd ---- */

        bool Guarded() { return minigame_guard::Now() == minigame_guard::Step::Ready; }

        void SetVitals() {
            coop::game::Vitals was;
            if (s_Vitals || !Guarded() || !coop::game::ReadVitals(was) || !coop::game::SetTemporaryVitals(s_Course->m_Hearts, s_Course->m_Stamina))
                return;
            s_Vitals = true;
            coop::game::Vitals now;
            coop::game::ReadVitals(now);
            Logging.Log("[botw-coop] minigame : voor iedereen gelijk, hartjes %d -> %d kwart, stamina %.0f -> %.0f (alleen in het geheugen)", was.m_Hearts,
                now.m_Hearts, static_cast<double>(was.m_StaminaMax), static_cast<double>(now.m_StaminaMax));
        }

        /* In de lucht en aan de wand maakt elke poort de stamina weer vol : zo telt sturen, en niet wie toevallig meer had. */
        void Refill() {
            if (s_Vitals && s_Course->m_Way != Way::Slide)
                coop::game::SetTemporaryVitals(s_Course->m_Hearts, s_Course->m_Stamina);
        }

        void DropVitals() {
            if (!s_Vitals || !coop::game::DropTemporaryVitals())
                return;
            s_Vitals = false;
            coop::game::Vitals now;
            coop::game::ReadVitals(now);
            Logging.Log("[botw-coop] minigame : eigen hartjes en stamina terug uit de spelgegevens, %d kwart en %.0f", now.m_Hearts, static_cast<double>(now.m_StaminaMax));
        }

        /* Klimrace : met klimkleding gaat het sneller, en niet iedereen heeft die. Uittrekken doet hij zelf. */
        bool PlainClothes(std::uint64_t now) {
            static std::uint64_t s_Next = 0;
            static bool s_Ok = false;
            if (now < s_Next)
                return s_Ok;
            s_Next = now + 1000;
            static coop::game::PouchEntry s_Armor[128];   /* het spel bewaart er hoogstens 100 */
            const int n = coop::game::ReadPouch(s_Armor, 128, 1u << 4 | 1u << 5 | 1u << 6);
            s_Ok = true;
            for (int i = 0; i < n; i++)
                s_Ok &= !s_Armor[i].m_Equipped || !together::FasterClimb(s_Armor[i].m_Name);
            if (!s_Ok && !s_Shown && Guarded()) {
                s_Shown = true;
                Say(Tr("Geen klimkleding: doe die uit ({P})", "No climbing gear: take it off ({P})"));
            }
            return s_Ok;
        }

        /* Heeft hij wat hij nodig heeft ? De boog en het schild krijgt hij vanzelf, in de tas die straks toch wordt teruggezet. */
        bool Geared(std::uint64_t now) {
            if (Shooting())
                return minigame_bow::Geared(Guarded(), now - s_Since, now);
            if (s_Course->m_Way == Way::Climb)
                return PlainClothes(now);
            if (s_Course->m_Way != Way::Slide)
                return true;
            return minigame_shield::Geared(Guarded(), now - s_Since, now);
        }

        /* ---- Verloop ---- */

        void Go(State state, std::uint64_t now) {
            static const char* const Names[] = { "uit", "opslaan", "vragen", "onderweg", "klaarstaan", "aftellen", "spelen", "klaar", "weggaan" };
            Logging.Log("[botw-coop] minigame : %s -> %s (partij %u, ronde %d)", Names[static_cast<int>(s_State.load())], Names[static_cast<int>(state)],
                static_cast<unsigned>(s_Run), s_Round);
            s_State.store(state, std::memory_order_release);
            s_Since = now;
            s_Shown = false;
            s_Tries = 0;
            s_Hold.store(state == State::Traveling || state == State::Countdown, std::memory_order_release);
            s_LegAt = now;
            s_ArrivedAt = s_SteadyAt = s_LoadedAt = s_LostAt = 0;
        }

        /* ---- Onze eigen baan (minigame_ramp) ---- */

        bool s_NoTrack[GameCount] = {};                /* het spel weigerde hem, deze keer niet meer proberen */
        bool s_WorldGone = false;                      /* bij het weggaan : het laadscherm is geweest */

        const coop::minigame_ramp::Track* TrackOf(const Course& c) { return c.m_Own != nullptr ? coop::minigame_ramp::Find(c.m_Own->m_Track) : nullptr; }
        bool TrackReady() { return coop::minigame_ramp::Now() == coop::minigame_ramp::Step::Ready; }

        void End(std::uint64_t now) {
            Clear();
            s_WorldGone = false;
            minigame_archery::Remove();
            coop::warmth::g_Comfort.store(false, std::memory_order_relaxed);
            DropVitals();
            s_Refused = s_Run;
            Tell(Phase::Gone);
            minigame_guard::Leave();
            Go(State::Leaving, now);
        }

        void Refuse(const char* why, std::uint64_t now, const char* reason = "") {
            s_Reason = reason[0] != '\0' ? reason : Tr("Kan nu niet", "Not possible now");
            Logging.Log("[botw-coop] minigame : kan nu niet, %s", why);
            End(now);
            Say(s_Reason);
        }

        void Begin(int index, bool started, bool with, std::uint32_t run, std::uint64_t now) {
            s_Index.store(index, std::memory_order_release);
            s_Course = &courses::All[index];
            s_Started = started;
            s_Together = with;
            s_Ran = false;
            s_Run = run;
            s_Round = 1;
            s_Party.Clear();
            s_Standing.Clear();
            s_LastTold = s_EndTold = false;
            s_Nos = 0;
            s_Ms = 0;
            s_Done = false;
            s_Ask = {};
            s_Reason = "";
            s_Again = false;
            if (!coop::warp::IsMovingLink())
                coop::warp::DropRequests("een minigame begint");
            s_Loads = coop::saves::ReadEvents().m_Loaded;
            s_Runner.Begin(*s_Course);
            minigame_archery::Begin(s_Run, s_Round);
            minigame_shield::Begin();
            minigame_bow::Begin();
            s_GearDone = false;
            Logging.Log("[botw-coop] minigame : %s, %s", Games[index].m_Id, !started ? "wij doen mee" : with ? "zelf begonnen" : "zelf begonnen, alleen");
            Go(State::Saving, now);
            minigame_guard::Enter();
        }

        /* Bij de start naast elkaar, op volgorde van spelernummer ; na een val midden in de baan. */
        void SpotAt(int gate, float out[3], float& yaw) {
            yaw = YawAt(*s_Course, gate);
            std::memcpy(out, gate < 0 ? s_Course->m_Start : s_Course->m_Gates[gate].m_Pos, 12);
            constexpr float Aside[] = { 0.0f, 1.8f, -1.8f, 3.6f };
            const int own = coop::players::g_Table.Own();
            const float side = gate < 0 && own >= 1 && own <= 4 ? Aside[own - 1] : 0.0f;
            out[0] += std::cos(yaw) * side;
            /* Tot het doek open is valt hij een paar meter. Na de finish blijft hij op het platform staan. */
            out[1] += gate >= 0 && s_Course->m_Way == Way::Fly && Now() != State::Finished ? 8.0f : 0.8f;
            out[2] -= std::sin(yaw) * side;
        }

        void InAir(bool open) {
            s_GlideUntil = open && s_Course->m_Way == Way::Fly ? coop::clock::NowMs() + GlideMs : 0;
            s_Leg = {};
        }

        /* Link en de camera naar de volgende poort. De camera draait mee zoals in het spel zelf : ZL even indrukken. Daarna kijken
           we of hij goed staat, en anders nog eens. Draait de speler zelf, dan houden we op. */
        void LookAt(float yaw) { s_Look = { true, yaw, 4, 0 }; }

        void KeepLook(std::uint64_t now) {
            Look& l = s_Look;
            if (!l.m_On)
                return;
            /* Het spel staat stil, of Link is nog niet aangekomen : dan doet ZL niets. */
            const std::uint8_t stance = coop::anim_state::Local();
            if (s_Put.m_Open || coop::warp::IsMovingLink() || coop::game::PauseReasons() != 0 || coop::cutscene::IsEventActive()
                || stance == coop::anim_state::Fall || coop::warp_rules::Climbing(stance)) {
                l.m_At = l.m_At != 0 ? now : 0;
                return;
            }
            if (l.m_At != 0 && now - l.m_At < 900)
                return;
            float x = 0.0f, z = 0.0f;
            const bool read = coop::game::ReadCameraHeading(x, z);
            const float off = read ? std::remainder(std::atan2(x, z) - l.m_Yaw, 6.2832f) : 0.0f;
            const bool good = read && std::fabs(off) < 0.35f, steered = l.m_At != 0 && s_SteeredMs.load(std::memory_order_relaxed) > l.m_At;
            if (good || steered || (l.m_At != 0 && !read) || l.m_Left <= 0) {
                Logging.Log("[botw-coop] minigame : camera %s, %.0f graden naast de baan, %d keer ZL", steered && !good ? "door de speler zelf gedraaid" : !read ? "niet te lezen"
                    : good ? "goed" : "NIET goed", static_cast<double>(off * 57.3f), 4 - l.m_Left);
                l.m_On = false;
                return;
            }
            l.m_Left--;
            l.m_At = now;
            if (stance == coop::anim_state::Ground || stance == coop::anim_state::Guard || stance == coop::anim_state::Sneak)
                coop::warp::Turn(l.m_Yaw);
            s_PressLook.Set(now, 300);
        }

        /* Hangt hij aan een wand of staat het spel nog stil, dan komt hij niet aan : KeepPut kijkt dat na. */
        bool PutAt(int gate, const char* why) {
            static std::uint64_t s_Next = 0;
            const std::uint64_t now = coop::clock::NowMs();
            if (coop::game::PauseReasons() != 0 || now < s_Next)
                return false;
            s_Next = now + 250;
            float spot[3], yaw = 0.0f;
            SpotAt(gate, spot, yaw);
            /* Lukte het net niet terwijl hij surft : ook van het schild af, dan volgt Link zijn lichaam weer. */
            const std::uint8_t stance = coop::anim_state::Local();
            if (coop::warp_rules::Climbing(stance) || (stance == coop::anim_state::Surf && s_Put.m_Open && s_Put.m_Gate == gate))
                s_PressDrop.Set(now, 150);
            if (!coop::warp::PlaceAt(spot[0], spot[1], spot[2], why))
                return false;
            const int tries = s_Put.m_Open && s_Put.m_Gate == gate ? s_Put.m_Tries + 1 : 1;
            s_Put = { true, gate, tries, { spot[0], spot[1], spot[2] }, now };
            s_FromMs = s_Ms;
            s_BackAt = 0;
            s_OutSince = 0;
            coop::warp::Turn(yaw);
            LookAt(yaw);
            s_Runner.Placed();
            InAir(gate >= 0);
            Refill();
            return true;
        }

        /* false : Link is nog onderweg naar de plek waar we hem neerzetten, dan telt nog niets. */
        bool KeepPut(const coop::game::PlayerState& st, std::uint64_t now) {
            Put& p = s_Put;
            if (!p.m_Open)
                return true;
            if (coop::warp::IsMovingLink() || coop::game::PauseReasons() != 0) {
                p.m_At = now;
                return false;
            }
            /* Vlak na het neerzetten lezen we onze eigen plek terug : even wachten, dan is het de echte van Link. */
            if (now - p.m_At < 250)
                return false;
            if (Far(p.m_Pos, st.m_Pos) < 12.0f) {
                p.m_Open = false;
                return true;
            }
            if (now - p.m_At < 500)
                return false;
            if (p.m_Tries < 4 && PutAt(p.m_Gate, "minigame nog eens"))
                return false;
            if (p.m_Tries >= 4 || now - p.m_At > 3000) {
                Logging.Log("[botw-coop] minigame : neerzetten lukt niet, Link blijft op (%.1f, %.1f, %.1f), houding %d", static_cast<double>(st.m_Pos[0]),
                    static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]), coop::anim_state::Local());
                p.m_Open = false;
            }
            return !p.m_Open;
        }

        void SayBack(Event e) {
            Say(e == Event::Missed ? Tr("Poort gemist: terug", "Missed a gate: back") : e == Event::Outside ? Tr("Buiten de baan: terug", "Off the course: back")
                : e == Event::Water ? Tr("In het water: terug", "In the water: back")
                : e == Event::Glided ? Tr("Zonder zweefdoek: terug", "No paraglider: back")
                : e == Event::Landed ? Tr("Geland: terug naar de laatste poort", "You landed: back to the last gate")
                : s_Course->m_Way == Way::Fly ? Tr("Te laag: terug naar de laatste poort", "Too low: back to the last gate") : Tr("Gevallen: terug naar de laatste poort", "You fell: back to the last gate"));
        }

        /* De laatste gehaalde poort waar hij kan staan, -1 : de start. */
        int LastSpot() {
            int gate = s_Runner.Next() - 1;
            while (gate >= 0 && s_Course->m_Gates[gate].m_Wall)
                gate--;
            return gate;
        }

        /* Een keer vanzelf opnieuw, op dezelfde plek : zonder eerst zijn hele save te laden. */
        bool TrackAgain(const char* why, std::uint64_t now) {
            if (s_Again || Now() > State::Countdown)
                return false;
            s_Again = true;
            Logging.Log("[botw-coop] minigame : %s, nog een keer proberen", why);
            coop::minigame_ramp::Want(nullptr);
            s_LegAt = now;
            s_ArrivedAt = s_SteadyAt = s_LoadedAt = 0;
            s_Tries = 0;
            return true;
        }

        /* Al LostMs niet op de baan : nooit zo aftellen of spelen. Bij het klaarstaan een keer opnieuw, anders naar huis. true : klaar hier. */
        bool GiveUp(const coop::game::PlayerState& st, std::uint64_t now) {
            if (now - s_LostAt < LostMs)
                return false;
            Logging.Log("[botw-coop] minigame : Link komt niet op de baan, hij staat op (%.1f, %.1f, %.1f), houding %d", static_cast<double>(st.m_Pos[0]),
                static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]), coop::anim_state::Local());
            if (Now() == State::Ready && !s_Again) {
                s_Again = true;
                s_Put = {};
                Go(State::Traveling, now);
                return true;
            }
            Refuse("Link komt niet op de baan", now, Tr("Dit lukt niet: je gaat terug naar huis", "This fails: taking you back home"));
            return true;
        }

        /* Los van de poorten, en ook bij de start en na de finish : van de baan af is terug naar de laatste poort. false : er is geen baan meer. */
        bool KeepOnTrack(const coop::game::PlayerState& st, std::uint64_t now) {
            const auto* track = TrackOf(*s_Course);
            const State state = Now();
            if (track != nullptr && state >= State::Traveling && coop::minigame_ramp::Now() == coop::minigame_ramp::Step::Broken) {
                if (TrackAgain("het spel weigerde een stuk", now))
                    return true;
                s_NoTrack[s_Index.load(std::memory_order_relaxed)] = true;
                Refuse("het spel weigert onze baan", now, Tr("De baan laadt niet: kies de minigame opnieuw", "The track won't load: pick the game again"));
                return false;
            }
            if (state < State::Ready || state > State::Finished) {
                s_OutSince = s_LostAt = 0;
                return true;
            }
            const bool placed = KeepPut(st, now);
            if (coop::game::PauseReasons() != 0) {
                s_OutSince = s_LostAt = 0;
                return true;
            }
            if (s_LostAt != 0 && GiveUp(st, now))
                return false;
            if (!placed || coop::warp::IsMovingLink()) {
                s_OutSince = 0;
                return true;
            }
            using namespace coop::minigame_bounds;
            const When when = state == State::Finished && s_Ms != NoTime ? When::After : state >= State::Playing ? When::During : When::Before;
            const Off off = Where(*s_Course, track, when, st.m_Pos);
            if (off == Off::No) {
                s_OutSince = s_LostAt = 0;
                return true;
            }
            if (s_LostAt == 0)
                s_LostAt = now;
            if (s_OutSince == 0)
                s_OutSince = now;
            if (now - s_OutSince < PatienceMs)
                return true;
            static const char* const Names[] = { "", "onder", "boven", "naast" };
            static std::uint64_t s_Said = 0;
            if (now - s_Said > 1000) {
                s_Said = now;
                Logging.Log("[botw-coop] minigame : %s de baan (%.1f, %.1f, %.1f), houding %d, terug", Names[static_cast<int>(off)], static_cast<double>(st.m_Pos[0]),
                    static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]), coop::anim_state::Local());
                SayBack(off == Off::Below ? Event::Fallen : Event::Outside);
            }
            s_OutSince = now;
            if (state == State::Playing)
                ToCheckpoint();
            else
                PutAt(when != When::Before ? LastSpot() : -1, "minigame terug op de baan");
            return true;
        }

        /* Klimmen is er alleen bij de klimrace : anders komt hij over de rand. Aan de wand laat hij meteen weer los. */
        void KeepOffWalls(std::uint64_t now) {
            static std::uint64_t s_Next = 0;
            if (Now() < State::Ready || s_Course->m_Way == Way::Climb || now < s_Next || !coop::warp_rules::Climbing(coop::anim_state::Local()))
                return;
            s_Next = now + 300;
            s_PressDrop.Set(now, 100);
            static std::uint32_t s_Logged = 0;
            if (s_Logged != s_Run) {
                s_Logged = s_Run;
                Logging.Log("[botw-coop] minigame : klimmen mag hier niet, Link laat los");
            }
        }

        void NewRound(int round, std::uint64_t now) {
            s_Round = round;
            s_Standing.Clear();
            s_LastTold = s_EndTold = false;
            s_Ms = 0;
            s_Done = false;
            Clear();
            s_Again = false;
            s_Runner.Begin(*s_Course);
            minigame_archery::Begin(s_Run, s_Round);
            minigame_shield::Begin();
            minigame_bow::Begin();
            s_GearDone = false;
            Go(State::Traveling, now);
        }

        void HearNo(int from) {
            for (int i = 0; i < s_Nos; i++)
                if (s_NoIds[i] == from)
                    return;
            if (s_Nos >= MaxOthers)
                return;
            s_NoIds[s_Nos++] = from;
            char msg[96];
            std::snprintf(msg, sizeof(msg), Tr("%s doet niet mee", "%s is not joining"), coop::net_probe::Name(from).c);
            Say(msg);
        }

        void HearInvite(const Heard& h, std::uint64_t now) {
            for (int i = 0; i < GameCount; i++) {
                if (std::strcmp(Games[i].m_Id, h.m_Status.m_Game) != 0)
                    continue;
                if (s_Ask.m_Run != h.m_Status.m_Run) {
                    s_Ask = { i, h.m_From, h.m_Status.m_Run, now, now };
                    Logging.Log("[botw-coop] minigame : J%d vraagt of wij meedoen met %s", h.m_From, Games[i].m_Id);
                    char msg[96];
                    std::snprintf(msg, sizeof(msg), Tr("%s vraagt: minigame? Zie het menu", "%s asks: minigame? See the menu"), coop::net_probe::Name(h.m_From).c);
                    Say(msg);
                }
                s_Ask.m_Last = now;
            }
        }

        void Hear(std::uint64_t now) {
            for (std::uint32_t tail = s_Tail.load(std::memory_order_relaxed); tail != s_Head.load(std::memory_order_acquire); ) {
                const Heard h = s_Queue[tail];
                tail = (tail + 1) % QueueSize;
                s_Tail.store(tail, std::memory_order_release);
                const bool busy = h.m_Status.m_Phase > Phase::Invite && h.m_Status.m_Phase < Phase::Gone;
                if (h.m_From > 0 && h.m_From < 16)
                    s_BusyMs[h.m_From] = busy ? now : 0;
                if (!coop::config::g_Minigames)
                    continue;
                if (Now() != State::Off && h.m_Status.m_Run == s_Run) {
                    s_Party.Hear(h.m_From, h.m_Status, now);
                    s_Standing.Hear(h.m_From, h.m_Status, s_Round, now);
                    if (h.m_Status.m_Phase == Phase::No || (h.m_Status.m_Phase == Phase::Gone && Now() == State::Inviting))
                        HearNo(h.m_From);
                    /* Is hij al bezig met een ander spel, dan antwoordt hij niet : niet op hem wachten. */
                } else if (Now() == State::Inviting && h.m_Status.m_Phase < Phase::Gone)
                    HearNo(h.m_From);
                else if (Now() == State::Off && h.m_Status.m_Phase == Phase::Invite && h.m_Status.m_Run != s_Refused)
                    HearInvite(h, now);
            }
            for (int i = 0; i < MaxOthers; i++)
                if (const Party::Other& o = s_Party.At(i); o.m_Id != 0 && !Party::Here(o, now))
                    s_Standing.Lost(o.m_Id);
            /* De vraag geldt niet meer : te laat, of hij is al begonnen. */
            if (s_Ask.m_Index >= 0 && (now - s_Ask.m_First > InviteMs + 5000 || now - s_Ask.m_Last > 3000))
                s_Ask = {};
        }

        void Arrive(std::uint32_t ms, std::uint64_t now) {
            const int index = s_Index.load(std::memory_order_relaxed);
            s_Ms = ms;
            s_Done = true;
            s_OldPoints = s_BestPoints[index];
            s_Record = !Shooting() && ms != NoTime && (s_Best[index] == 0 || ms < s_Best[index]);
            if (s_Record)
                s_Best[index] = ms;
            char time[16];
            TimeText(ms, time, sizeof(time));
            if (Shooting())
                Logging.Log("[botw-coop] minigame : binnen, tijd %s, %d punten", time, Score());
            else
                Logging.Log("[botw-coop] minigame : binnen, tijd %s, %d van %d poorten, beste tijd %d", time, s_Runner.Next(), s_Course->m_Count, s_Record);
            Go(State::Finished, now);
        }

        void StartLeg(const coop::game::PlayerState& st, std::uint64_t now) {
            std::memcpy(s_Leg.m_Pos, st.m_Pos, sizeof(s_Leg.m_Pos));
            s_Leg.m_Ms = now;
        }

        /* Voor het bijstellen van de helling van een zweefbaan. */
        void EndLeg(const coop::game::PlayerState& st, std::uint64_t now) {
            if (s_Course->m_Way != Way::Fly || s_Leg.m_Ms == 0 || now - s_Leg.m_Ms < 500)
                return;
            const float s = static_cast<float>(now - s_Leg.m_Ms) / 1000.0f;
            Logging.Log("[botw-coop] minigame : stuk %d gezweefd met %.1f m/s, %.1f m/s omlaag, %.1f m boven het midden van de poort", s_Runner.Next(),
                static_cast<double>(Flat(s_Leg.m_Pos, st.m_Pos) / s), static_cast<double>((s_Leg.m_Pos[1] - st.m_Pos[1]) / s),
                static_cast<double>(st.m_Pos[1] - s_Course->m_Gates[s_Runner.Next() - 1].m_Pos[1]));
            StartLeg(st, now);
        }

        /* Boogschieten : de klok telt af, en hij blijft op zijn plek. De treffers telt minigame_archery. */
        void PlayShoot(const coop::game::PlayerState& st, std::uint64_t now) {
            const std::uint64_t gone = now - s_Clock;
            s_Ms = gone < s_Course->m_LimitMs ? static_cast<std::uint32_t>(gone) : s_Course->m_LimitMs;
            minigame_screen::ShowTime(s_Course->m_LimitMs - s_Ms);
            float spot[3], yaw = 0.0f;
            SpotAt(-1, spot, yaw);
            if (s_Ms == s_Course->m_LimitMs)
                Arrive(s_Ms, now);
            else if (!coop::warp::IsMovingLink() && !s_Put.m_Open && Far(spot, st.m_Pos) > s_Course->m_Off) {
                static std::uint64_t s_Next = 0;
                if (now < s_Next)
                    return;
                s_Next = now + 1000;
                Say(Tr("Blijf op je plek: terug", "Stay at your spot: back"));
                ToCheckpoint();
            }
        }

        /* Van het schild af, zoals een speler dat doet : B. */
        void OffShield(std::uint64_t now) {
            static std::uint64_t s_Next = 0;
            if (now < s_Next || coop::anim_state::Local() != coop::anim_state::Surf)
                return;
            s_Next = now + 700;
            s_PressDrop.Set(now, 150);
        }

        /* Schildbaan, voorbij de finish : van het schild af, en stil voor de wand. Het snelle schild remt zelf bijna niet. */
        void Brake(const coop::game::PlayerState& st, std::uint64_t now) {
            static std::uint64_t s_Next = 0;
            if (s_Course->m_Way != Way::Slide || TrackOf(*s_Course) == nullptr || s_Ms == NoTime || now - s_Since > 8000)
                return;
            OffShield(now);
            const float yaw = YawAt(*s_Course, s_Course->m_Count - 1), *gate = s_Course->m_Gates[s_Course->m_Count - 1].m_Pos;
            const float x = st.m_Pos[0] - gate[0], z = st.m_Pos[2] - gate[2], past = x * std::sin(yaw) + z * std::cos(yaw);
            const float speed = coop::minigame_ramp::Speed();
            if (now < s_Next || coop::warp::IsMovingLink() || !coop::minigame_ramp_rules::MustStop(past, speed))
                return;
            s_Next = now + 600;                        /* de snelheid telt over een kwart seconde */
            const float back = past > 18.0f ? past - 18.0f : 0.0f;
            const bool ok = coop::warp::PlaceAt(st.m_Pos[0] - std::sin(yaw) * back, gate[1] + 0.8f, st.m_Pos[2] - std::cos(yaw) * back, "minigame remmen na de finish");
            Logging.Log("[botw-coop] minigame : %.0f m voorbij de finish nog %.1f m/s, stilgezet : %s", static_cast<double>(past), static_cast<double>(speed),
                ok ? "goed" : "GEWEIGERD");
        }

        /* Ligt de baan voor hem er straks niet, dan ruim ervoor terug naar de laatste poort, tot er weer genoeg ligt. Hij verliest er niets mee :
           zijn klok staat dan weer op de tijd van die poort. Opgeven doen we nooit. true : hij wacht. */
        bool AwaitTrack(const coop::game::PlayerState& st, std::uint64_t now) {
            if (s_Course->m_Way != Way::Slide || TrackOf(*s_Course) == nullptr)
                return false;
            const bool moving = coop::warp::IsMovingLink() || s_Put.m_Open;
            float spot[3], yaw = 0.0f;
            SpotAt(LastSpot(), spot, yaw);
            if (!s_NoFloor) {
                if (moving || !coop::minigame_ramp::MustWait(st.m_Pos))
                    return false;
                s_NoFloor = true;
                s_Ms = s_FromMs;
                Logging.Log("[botw-coop] minigame : de baan ligt er nog niet, terug naar poort %d en wachten (Link op %.1f, %.1f, %.1f)", LastSpot() + 1,
                    static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]));
                Say(Tr("Even wachten: de baan komt eraan", "One moment: the track is loading"));
                PutAt(LastSpot(), "minigame wacht op de baan");
            } else if (!moving && Far(spot, st.m_Pos) > 12.0f)
                PutAt(LastSpot(), "minigame wacht op de baan");
            else if (!moving && coop::minigame_ramp::MayGo(spot)) {
                s_NoFloor = false;
                Logging.Log("[botw-coop] minigame : de baan ligt er weer, verder op %u ms", static_cast<unsigned>(s_FromMs));
                Say(Tr("De baan ligt er: ga maar!", "The track is ready: go!"));
            }
            OffShield(now);                            /* anders glijdt hij bij de poort weer weg */
            s_Runner.Placed();
            s_Clock = now - s_FromMs;
            s_Ms = s_FromMs;
            return true;
        }

        void Play(const coop::game::PlayerState& st, std::uint64_t now) {
            if (Shooting()) {
                PlayShoot(st, now);
                return;
            }
            const std::uint8_t stance = coop::anim_state::Local();
            if (s_NoFloor)
                s_Clock = now - s_FromMs;
            const std::uint64_t before = s_LastFrame > s_Clock ? s_LastFrame : s_Clock;
            s_Ms = static_cast<std::uint32_t>(now - s_Clock);
            minigame_screen::ShowTime(s_Ms);
            if (s_Standing.First() && !s_LastTold) {
                s_LastTold = true;
                Say(Tr("De eerste is binnen: nog 2 minuten", "The first has finished: 2 minutes left"));
            }
            if (now - s_Clock > s_Course->m_LimitMs || s_Standing.Late(now)) {
                Logging.Log("[botw-coop] minigame : de tijd is om");
                Arrive(NoTime, now);
                return;
            }
            if (AwaitTrack(st, now))
                return;
            if (stance == coop::anim_state::Glide)
                s_GlideUntil = 0;
            else if (now < s_GlideUntil)
                coop::warp::PressGlider();
            if (coop::warp::IsMovingLink() || s_Put.m_Open)
                return;
            if (s_Leg.m_Ms == 0 && stance == coop::anim_state::Glide)
                StartLeg(st, now);
            if (stance == coop::anim_state::Glide && s_Course->m_Way == Way::Fly && s_Course->m_Own != nullptr && coop::game::PauseReasons() == 0)
                minigame_glide::Hold(st, now);
            const Event e = s_Runner.Step(st.m_Pos, stance, now);
            if (const auto& skip = s_Runner.Skipped(); skip.m_On)
                Logging.Log("[botw-coop] minigame : langs poort %d, telt niet : %.1f m opzij, %.1f m boven het midden, houding %d", s_Runner.Next() + 1,
                    static_cast<double>(skip.m_Side), static_cast<double>(skip.m_Up), stance);
            if (e == Event::Passed || e == Event::Finish) {
                EndLeg(st, now);
                Refill();
            }
            if (e == Event::Passed || e == Event::Finish) {
                /* De poort lag ergens tussen het vorige beeld en dit : de tijd ook. */
                const std::uint64_t at = before + static_cast<std::uint64_t>(static_cast<float>(now - before) * s_Runner.PassedPart());
                const auto ms = static_cast<std::uint32_t>(at - s_Clock);
                if (e == Event::Finish) {
                    Arrive(ms > 0 ? ms : 1, now);
                    return;
                }
                s_FromMs = ms;
                char time[16], msg[64];
                TimeText(ms, time, sizeof(time));
                std::snprintf(msg, sizeof(msg), Tr("Poort %d van %d   %s", "Gate %d of %d   %s"), s_Runner.Next(), s_Course->m_Count, time);
                /* Staat de volgende poort er nog niet, dan geen melding over de regel heen die zegt waar hij is. */
                if (GatesStand(1))
                    Say(msg);
                Logging.Log("[botw-coop] minigame : %s, houding %d%s", msg, stance, GatesStand(1) ? "" : ", DE VOLGENDE POORT STAAT ER NOG NIET");
            } else if (e == Event::WrongWay) {
                Logging.Log("[botw-coop] minigame : poort %d telt niet, houding %d", s_Runner.Next() + 1, stance);
                if (!s_WayTold)
                    Say(s_Course->m_Way == Way::Fly ? Tr("Vlieg met je zweefdoek door de poort", "Glide through the gate") : Tr("Zonder zweefdoek door de poort", "No paraglider through the gate"));
                s_WayTold = true;
            } else if (Back(e)) {
                Logging.Log("[botw-coop] minigame : terug naar poort %d, reden %d, Link op (%.1f, %.1f, %.1f)", s_Runner.Next(), static_cast<int>(e),
                    static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]));
                SayBack(e);
                ToCheckpoint();
            }
        }

        void Travel(const coop::game::PlayerState& st, std::uint64_t now) {
            float spot[3], yaw = 0.0f;
            SpotAt(-1, spot, yaw);
            const float d = Far(spot, st.m_Pos);
            char stage[64];
            const bool outside = coop::game::ReadStageKey(stage) && std::strcmp(stage, "MainField") == 0;
            static std::uint64_t s_Next = 0;
            /* Onze eigen baan hangt in de lucht. De reis gaat meteen naar de startplek : zolang het spel laadt staat Link daar stil, en het laadt
               door tot ook onze stukken er zijn. Pas bij Demo025_0 (elke aankomst, gemeten) loopt alles weer, en dan ligt de baan er al. */
            const auto* track = TrackOf(*s_Course);
            const float near = track != nullptr ? 190.0f : 240.0f;
            const bool here = outside && d <= near;
            if (track != nullptr && here)
                coop::minigame_ramp::Want(track->m_Id);    /* meteen, ook als de reis zelf nog op de grond om Link heen wacht */
            if (coop::warp::IsBusy())
                return;
            if (here && s_ArrivedAt == 0)
                s_ArrivedAt = now;
            if (s_Loading && here) {
                const bool ready = track == nullptr || TrackReady();
                if (ready && s_LoadedAt == 0)
                    s_LoadedAt = now;
                const bool told = coop::cutscene::PlayedLocallySinceMs("Demo025_0", s_AskedAt);
                if (told ? coop::cutscene::IsEventActive() : s_LoadedAt == 0 || now - s_LoadedAt < EventMs) {
                    if (!ready && !told && now - s_ArrivedAt > TrackMs && !TrackAgain("onze baan komt niet", now))
                        Refuse("onze baan komt niet", now);
                    return;
                }
                Logging.Log("[botw-coop] minigame : het spel is klaar met laden (%s), Link %.1f m van de start, baan %s", told ? "gemeld" : "NIET gemeld",
                    static_cast<double>(d), ready ? "staat er" : "NOG NIET");
                s_Loading = false;
            }
            bool ground = outside && coop::game::IsTerrainReady(st.m_Pos);
            if (track != nullptr) {
                ground = TrackReady();
                if (!ground && here) {
                    if (now - s_ArrivedAt > TrackMs && !TrackAgain("onze baan komt niet", now))
                        Refuse("onze baan komt niet", now);
                    return;
                }
            }
            /* Pas "klaar" als hij er ook echt staat. */
            const bool close = outside && d < (track != nullptr ? 8.0f : 30.0f) && ground && !coop::warp::IsMovingLink();
            if (!close)
                s_SteadyAt = 0;
            else if (s_SteadyAt == 0)
                s_SteadyAt = now;
            if (close && now - s_SteadyAt < 400)
                return;                                 /* vlak na het neerzetten lezen we onze eigen plek terug */
            if (close) {
                s_Put = {};
                Logging.Log("[botw-coop] minigame : bij de start, %.1f m ernaast", static_cast<double>(d));
                LookAt(yaw);
                Go(State::Ready, now);
                return;
            }
            if (now < s_Next || coop::cutscene::IsEventActive() || coop::game::PauseReasons() != 0)
                return;
            if (now - s_LegAt > TravelMs || s_Tries >= 5) {
                if (TrackAgain("de startplek is niet te bereiken", now))
                    return;
                Refuse("de startplek is niet te bereiken", now, Tr("Dit lukt niet: je gaat terug naar huis", "This fails: taking you back home"));
                return;
            }
            s_Next = now + 1500;
            coop::warp::DropRequests("minigame");
            if (here) {
                s_Tries++;
                PutAt(-1, "minigame");
            } else if (coop::warp::TravelTo(spot, yaw, "minigame")) {
                s_Tries++;
                s_LegAt = s_AskedAt = now;
                s_ArrivedAt = s_LoadedAt = 0;
                s_Loading = true;
                s_Cover = track != nullptr;
            }
        }

        /* Het laadscherm blijft tot het begin van de baan er is ; het spel wacht daar zelf ook op. */
        void KeepCover() {
            if (s_Cover) {
                if (Now() != State::Traveling || !s_Loading || (s_ArrivedAt != 0 && TrackReady()))
                    s_Cover = false;
            }
            coop::minigame_ramp::OnlyStart(Now() == State::Traveling);
            if (Active() && s_Course->m_Own != nullptr) {
                const int gate = LastSpot();
                coop::minigame_ramp::Back(gate >= 0 ? s_Course->m_Gates[gate].m_Pos : s_Course->m_Start);
            }
            minigame_screen::HoldLoading(s_Cover);
        }

        /* Een server zonder beste tijden stuurt niets : dan geldt wat er deze keer gereden is. */
        void TakeBoard() {
            Board in;
            if (!s_BoardIn.TryLoad(in) || in.m_Version == s_Board.m_Version)
                return;
            s_Board = in;
            for (int i = 0; i < GameCount; i++) {
                s_Best[i] = in.m_Best[i].m_OwnMs;
                s_BestPoints[i] = in.m_Best[i].m_OwnGates;
            }
        }

        /* Een tijd, of "23 punten". */
        void ValueText(std::uint32_t ms, int points, char* out, std::size_t cap) {
            if (Shooting())
                std::snprintf(out, cap, points == 1 ? Tr("%d punt", "%d point") : Tr("%d punten", "%d points"), points);
            else
                TimeText(ms, out, cap);
        }

        /* Onder de uitslag : het record van deze wereld. */
        void NoteRecord() {
            const int index = s_Index.load(std::memory_order_relaxed);
            const Best& b = s_Board.m_Best[index];
            RecordLine line;
            if (b.m_Ms != 0) {
                char time[24];
                ValueText(b.m_Ms, b.m_Gates, time, sizeof(time));
                char name[sizeof(b.m_Name)];   /* te lang : de naam korter, nooit de tijd */
                coop::ClipText(name, sizeof(name), b.m_Name, minigame_menu::HudChars - coop::TextLength("Record:    ") - coop::TextLength(time));
                std::snprintf(line.m_Text, sizeof(line.m_Text), "Record: %s   %s", name, time);
            } else if (Shooting() ? s_BestPoints[index] > 0 : s_Best[index] != 0) {
                char time[24];
                ValueText(s_Best[index], s_BestPoints[index], time, sizeof(time));
                std::snprintf(line.m_Text, sizeof(line.m_Text), Tr("Jouw beste: %s", "Your best: %s"), time);
            }
            s_RecordLine.Store(line);
        }

        void ShowOwnPlace() {
            Result r[MaxResults];
            const int n = Results(r);
            for (int i = 0; i < n; i++) {
                if (r[i].m_Id != 0 || r[i].m_Place == 0)
                    continue;
                char time[24], msg[96];
                ValueText(r[i].m_TimeMs, r[i].m_Gate, time, sizeof(time));
                std::snprintf(msg, sizeof(msg), Tr("Jij bent nummer %d   %s", "You are number %d   %s"), r[i].m_Place, time);
                Say(msg);
            }
        }

        /* START volgens de server, 0 : niet bekend. */
        std::uint64_t ServerStart() {
            together::Go go;
            return s_Together && s_GoIn.TryLoad(go) && go.m_Run == s_Run && go.m_Round == s_Round ? go.m_At : 0;
        }

        /* Link staat echt op de baan, en die is lang genoeg om te beginnen, met de eerste poort erbij. */
        bool OnSpot(std::uint64_t now) {
            const bool track = TrackOf(*s_Course) == nullptr || coop::minigame_ramp::Long(), gate = s_Course->m_Count == 0 || s_Gates[0].m_Actor != 0;
            return !s_Put.m_Open && s_LostAt == 0 && ((track && gate) || now - s_Since > LongMs);
        }

        void WaitReady(const coop::game::PlayerState& st, std::uint64_t now) {
            if (Shooting() && minigame_archery::Broken()) {
                Refuse("de doelen bestaan niet in deze mod-bestanden", now);
                return;
            }
            /* Zo laat aangekomen dat de anderen deze ronde al uit hebben en opnieuw beginnen : meedoen met die ronde. Anders wacht hij hier
               op een start die niet meer komt. */
            if (const int round = s_Party.NewestRound(now); round > s_Round) {
                Logging.Log("[botw-coop] minigame : de anderen zijn al bij ronde %d, wij doen daarmee mee", round);
                NewRound(round, now);
                return;
            }
            KeepCourse(st, false);
            SetVitals();
            s_GearDone = Geared(now);
            const bool own = s_GearDone && OnSpot(now) && now - s_Since >= ReadMs && !minigame_signs::Busy()
                && (GatesStand(3) || now - s_Since > GateMs);
            static std::uint64_t s_AllSince = 0;
            if (!own || !s_Party.AllReady(s_Round, now))
                s_AllSince = 0;
            else if (s_AllSince == 0)
                s_AllSince = now;
            /* Samen bepaalt de server de start. Een oudere doet dat niet : na even wachten begint een van ons, en de rest volgt. */
            const std::uint64_t patience = s_Party.Count(now) > 0 ? together::OldServerMs : 0;
            const bool lead = own && s_Party.Lead(coop::session::g_LocalId.load(), s_Started, now);
            if (ServerStart() != 0 || s_Party.Going(s_Round, now)
                || (lead && ((s_AllSince != 0 && now - s_AllSince >= patience) || now - s_Since > WaitMs + 2 * patience))) {
                s_AllSince = 0;
                Go(State::Countdown, now);
            }
        }

        void CountDown(const coop::game::PlayerState& st, std::uint64_t now) {
            KeepCourse(st, false);
            if (s_Tries == 0) {
                s_Tries = PutAt(-1, "minigame start") ? 1 : 0;
                s_WayTold = false;
            }
            const std::uint64_t start = ServerStart();
            if (!s_Shown && now + CountMs >= start && s_Tries != 0 && !s_Put.m_Open && !coop::warp::IsMovingLink() && minigame_screen::CountDown()) {
                s_Shown = true;
                s_Clock = now;
                Logging.Log("[botw-coop] minigame : 3-2-1 van het spel in beeld");
            }
            /* Het scherm zegt zelf wanneer ; komt het niet, dan na zes seconden toch. Met een moment van de server telt alleen dat. */
            if (start != 0 ? now >= start : (s_Shown && now - s_Clock > 1000 && minigame_screen::Started()) || now - s_Since > (coop::game::PauseReasons() != 0 ? 10 * CountMs : CountMs + 3000)) {
                Logging.Log("[botw-coop] minigame : START na %lu ms (%s%s)", now - s_Since, s_Shown ? "scherm van het spel" : "zonder scherm",
                    start != 0 ? ", moment van de server" : "");
                s_Clock = start != 0 ? start : now;
                s_Runner.Placed();
                s_FromMs = 0;
                s_NoFloor = false;
                if (Shooting())
                    minigame_archery::Start(s_Clock);
                Go(State::Playing, now);
            }
        }

        /* De uitslag is verteld : nog eens of terug ? Met dezelfde vraag als bij teleporteren (een stick vasthouden), of in het menu. Geen
           antwoord : vanzelf terug. Tijdens een gesprek of een open menu staat de tijd stil. */
        void Choose(std::uint64_t now) {
            if (!s_EndTold || now - s_Since < 8000)
                return;
            if (const int choice = s_Choice.exchange(0, std::memory_order_acquire); choice != 0 && s_ChoiceAt != 0) {
                Logging.Log("[botw-coop] minigame : gekozen, %s", choice > 0 ? "nog eens" : "terug");
                if (choice > 0)
                    NewRound(s_Round + 1, now);
                else
                    End(now);
                return;
            }
            if (s_ChoiceAt != 0)
                s_ResultUntil.store(now + 500, std::memory_order_relaxed);    /* de uitslag blijft staan zolang de vraag er staat */
            const std::uint64_t gap = now - s_LastFrame;
            const bool busy = minigame_signs::HoldPads() || MenuOpen();
            if (s_ChoiceAt == 0) {
                if (busy)
                    return;
                s_ChoiceAt = now;
                coop::tpa::AskGame(true);
                Logging.Log("[botw-coop] minigame : nog eens of terug, %lu s de tijd", ChoiceMs / 1000);
            } else if (busy || gap > 500)
                s_ChoiceAt += gap;
            else if (now - s_ChoiceAt > ChoiceMs) {
                Logging.Log("[botw-coop] minigame : geen keuze gemaakt, vanzelf terug");
                End(now);
            }
        }

        void Finished(std::uint64_t now) {
            if (s_Tries == 0 && s_Ms != NoTime) {
                s_Tries = 1;
                minigame_screen::ShowTime(Shooting() ? 0 : s_Ms);
                Logging.Log("[botw-coop] minigame : scherm Finish %s", minigame_screen::Finish() ? "in beeld" : "geweigerd");
            }
            if (!s_Shown && now - s_Since > 3500) {
                s_Shown = true;
                minigame_screen::HideTime();
                if (Shooting()) {
                    /* Nu pas : de server kan het laatste doel nog aan een ander geven. */
                    int& best = s_BestPoints[s_Index.load(std::memory_order_relaxed)];
                    s_Record = Score() > s_OldPoints;
                    best = Score() > best ? Score() : best;
                    Logging.Log("[botw-coop] boogschieten : uitslag %d punten, beste was %d", Score(), s_OldPoints);
                }
                if (s_Record || s_Ms == NoTime)
                    minigame_screen::Outcome(s_Ms != NoTime);
                s_RecordLine.Store(RecordLine {});
                s_ResultUntil.store(now + ResultMs, std::memory_order_relaxed);
                if (s_Standing.Racing() > 0)
                    ShowOwnPlace();
            }
            /* De hele uitslag pas als iedereen klaar is ; wie dan nog bezig is, heeft zijn tijd gehad. */
            if (s_Shown && !s_EndTold && (s_Standing.Racing() == 0 || now - s_Since > together::LastMs + 10000)) {
                s_EndTold = true;
                Logging.Log("[botw-coop] minigame : iedereen is klaar, uitslag");
                NoteRecord();
                s_ResultUntil.store(now + ResultMs, std::memory_order_relaxed);
            }
            if (now - s_Since > 8000)
                minigame_screen::HideOutcome();
            if (const int round = s_Party.NewestRound(now); round > s_Round && s_EndTold && now - s_Since > 8000) {
                NewRound(round, now);
                Say(Tr("Nog een keer! Stoppen kan in het menu", "One more time! Stop in the menu"));
                return;
            }
            Choose(now);
        }

        void Leaving(std::uint64_t now) {
            /* De baan blijft tot het laadscherm onder hem staan. */
            const bool world = coop::game::IsWorldReady(), over = minigame_guard::Now() == minigame_guard::Step::Idle;
            s_WorldGone |= !world;
            if (world && (s_WorldGone || over))
                coop::minigame_ramp::Want(nullptr);
            if (!world || !over)
                return;
            DropVitals();
            Go(State::Off, now);
            if (s_Ran)
                Say(Tr("Minigame voorbij", "Minigame over"));
        }

        void Step(std::uint64_t now) {
            const State state = Now();
            const auto guard = minigame_guard::Now();
            if (state == State::Leaving) {
                Leaving(now);
                return;
            }
            coop::game::PlayerState st;
            if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::game::IsWorldReady()) {
                ForgetGates();
                minigame_track::Forget();
                coop::notify::Cancel(coop::notify::TagMinigame);
                minigame_archery::Forget();
                minigame_screen::Forget();
                s_Runner.Placed();
                return;
            }
            /* Een save geladen (dood, of zelf) : deze partij hoort er niet meer bij. */
            if (coop::saves::ReadEvents().m_Loaded != s_Loads) {
                Refuse("er is een save geladen", now);
                return;
            }
            if (state >= State::Traveling) {
                s_Ran = true;
                coop::player_damage::g_SafeUntilMs.store(now + 1000, std::memory_order_relaxed);
                coop::warmth::g_Comfort.store(true, std::memory_order_relaxed);
            }
            /* Een open menu : wat er nog in de wachtrij staat is erna oud nieuws. */
            if (MenuOpen() && state != State::Ready)
                coop::notify::Cancel(coop::notify::TagMinigame);
            if (!KeepOnTrack(st, now))
                return;
            if (Active())
                KeepLook(now), KeepOffWalls(now);
            if (Shooting() && state >= State::Ready)
                minigame_archery::OnFrame(st.m_Pos, s_Party.Count(now) == 0, now);
            if (state == State::Countdown || state == State::Playing) {
                /* Liepen de anderen al toen hij aankwam, dan kreeg hij bij het klaarstaan geen tijd voor zijn boog of schild : nu nog afmaken.
                   Zonder zou bij boogschieten geen enkel schot van hem tellen. */
                if (!s_GearDone && (Shooting() || s_Course->m_Way == Way::Slide))
                    s_GearDone = Geared(now);
                if (Shooting())
                    minigame_bow::Keep(Guarded() && s_GearDone, now);
            }
            switch (state) {
                case State::Saving:
                    if (guard == minigame_guard::Step::Ready)
                        Go(s_Started && s_Together ? State::Inviting : State::Traveling, now);
                    else if (guard == minigame_guard::Step::Refused || now - s_Since > SaveLimitMs)
                        Refuse("opslaan mocht niet", now, minigame_guard::Reason());
                    else if (!s_Shown && now - s_Since > 1000 && minigame_guard::Reason()[0] != '\0') {
                        s_Shown = true;
                        Say(Tr("Even wachten: het spel moet eerst opslaan", "One moment: the game has to save first"));
                    }
                    break;
                case State::Inviting:
                    if (now - s_Since <= InviteMs && s_Party.Count(now) + s_Nos < coop::players::g_Table.Count())
                        break;
                    Logging.Log("[botw-coop] minigame : %d doen mee, %d niet, na %lu ms", s_Party.Count(now), s_Nos, now - s_Since);
                    if (s_Party.Count(now) + 1 < Games[s_Index.load(std::memory_order_relaxed)].m_MinPlayers)
                        Refuse("te weinig spelers", now);
                    else {
                        if (s_Party.Count(now) == 0)
                            Say(Tr("Niemand doet mee: je speelt alleen", "Nobody joins: you play alone"));
                        Go(State::Traveling, now);
                    }
                    break;
                case State::Traveling: Travel(st, now); break;
                case State::Ready: WaitReady(st, now); break;
                case State::Countdown: CountDown(st, now); break;
                case State::Playing:
                    /* Uit het menu gekozen : dan staat het spel nog stil en mag Link niet verplaatst worden. Zodra het weer loopt alsnog. */
                    if (s_BackAt != 0 && now - s_BackAt > BackLimitMs)
                        s_BackAt = 0;
                    else if (s_BackAt != 0 && coop::game::PauseReasons() == 0)
                        ToCheckpoint();
                    KeepCourse(st, true);
                    if (s_Course->m_Way == Way::Slide)
                        minigame_shield::Keep(st.m_Pos, now);
                    Play(st, now);
                    break;
                case State::Finished: Brake(st, now); Finished(now); break;
                default: break;
            }
            switch (Now()) {
                case State::Inviting: Tell(Phase::Invite); break;
                case State::Saving:
                case State::Traveling: Tell(Phase::Coming); break;
                case State::Ready: Tell(Geared(now) && OnSpot(now) && !minigame_signs::Busy() ? Phase::Ready : Phase::Coming); break;
                case State::Countdown: Tell(Phase::Go); break;
                case State::Playing: Tell(Phase::Playing); break;
                case State::Finished: Tell(Phase::Done); break;
                default: break;
            }
        }
    }

    int Count() { return coop::config::g_Minigames ? GameCount : 0; }
    const Info& Get(int index) { return Games[index >= 0 && index < GameCount ? index : 0]; }
    State Now() { return s_State.load(std::memory_order_acquire); }
    bool Active() { return Now() != State::Off; }
    int Current() { return Active() ? s_Index.load(std::memory_order_acquire) : -1; }
    const char* Reason() { return s_Reason; }
    bool HoldPads() { return s_Hold.load(std::memory_order_acquire) || minigame_screen::LoadingHeld(); }
    bool Playing(int id) { return id > 0 && id < 16 && s_BusyMs[id] != 0 && coop::clock::NowMs() - s_BusyMs[id] < 4000; }
    constexpr std::uint64_t ButtonZL = 1ull << 8, ButtonB = 1ull << 1;
    std::uint64_t Press() {
        const std::uint64_t now = coop::clock::NowMs();
        return (s_PressLook.Down(now) ? ButtonZL : 0) | (s_PressDrop.Down(now) ? ButtonB : 0);
    }
    std::uint64_t FilterPad(std::uint64_t buttons, int lookX, int lookY) {
        const std::uint64_t now = coop::clock::NowMs();
        if (std::abs(lookX) > 8000 || std::abs(lookY) > 8000)
            s_SteeredMs.store(now, std::memory_order_relaxed);
        return minigame_lock::FilterPad(buttons) & ~((s_PressLook.Loose(now) ? ButtonZL : 0) | (s_PressDrop.Loose(now) ? ButtonB : 0));
    }
    bool ResultOn() { return Now() == State::Finished && coop::clock::NowMs() < s_ResultUntil.load(std::memory_order_relaxed) && !MenuOpen(); }

    bool Record(char* out, std::size_t cap) {
        RecordLine line;
        if (!s_RecordLine.TryLoad(line) || line.m_Text[0] == '\0')
            return false;
        std::snprintf(out, cap, "%s", line.m_Text);
        return true;
    }

    static bool HasTrack(int index) { return courses::All[index].m_Own == nullptr || (TrackOf(courses::All[index]) != nullptr && !s_NoTrack[index]); }

    bool Offered(int index) {
        if (courses::All[index].m_Own != nullptr)
            return HasTrack(index);
        for (int i = 0; i < GameCount; i++)
            if (courses::All[i].m_Own != nullptr && courses::All[i].m_Way == courses::All[index].m_Way && HasTrack(i))
                return false;
        return true;
    }

    /* Zonder zweefdoek geen zweefrace : het verhaal geeft hem, de mod niet. */
    static bool CanPlay(int index) {
        if (!HasTrack(index)) {
            s_Reason = Tr("Baan ontbreekt: werk de mod bij in de launcher", "Track missing: update the mod in the launcher");
            return false;
        }
        if (courses::All[index].m_Way != Way::Fly || coop::warp::HasGlider())
            return true;
        s_Reason = Tr("Hiervoor heb je het zweefdoek nodig", "You need the paraglider for this");
        return false;
    }

    bool Start(int index, bool together) {
        s_Reason = "";
        if (index < 0 || index >= Count())
            return false;
        if (Active()) {
            s_Reason = Tr("Er loopt al een minigame", "A minigame is already running");
            return false;
        }
        coop::game::PlayerState st;
        /* Filmpje, reis of opslag : dat gaat zo over, minigame_guard wacht daar even op. */
        if (!coop::game::IsWorldReady() || !coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || minigame_guard::Now() != minigame_guard::Step::Idle) {
            s_Reason = Tr("Kan nu niet", "Not possible now");
            return false;
        }
        if (!CanPlay(index))
            return false;
        if (together && coop::players::g_Table.Count() == 0) {
            s_Reason = Tr("Er is nu niemand om mee te spelen", "There is nobody to play with now");
            return false;
        }
        const std::uint64_t now = coop::clock::NowMs();
        const auto id = static_cast<std::uint32_t>(coop::session::g_LocalId.load()) & 0xff;
        Begin(index, true, together, id << 24 | (static_cast<std::uint32_t>(now) & 0xffffff) | 1u, now);
        if (courses::All[index].m_Own == nullptr && Offered(index))   /* de noodoplossing : zeg ook waarom */
            Say(Tr("Baan ontbreekt: werk de mod bij in de launcher", "Track missing: update the mod in the launcher"));
        return true;
    }

    void Restart() {
        /* Midden in een race met anderen niet : dan was hij die kwijt. */
        if (Now() != State::Finished && (Now() != State::Playing || Together()))
            return;
        const std::uint64_t now = coop::clock::NowMs();
        const int newest = s_Party.NewestRound(now);
        NewRound(newest > s_Round ? newest : s_Round + 1, now);
    }

    int Racing() { return s_Standing.Racing(); }
    bool Together() { return s_Standing.At(0).m_Id != 0; }

    void ToCheckpoint() {
        if (Now() != State::Playing || coop::warp::IsMovingLink())
            return;
        if (PutAt(LastSpot(), "minigame terug") || s_BackAt != 0)
            return;
        s_BackAt = coop::clock::NowMs();
        Logging.Log("[botw-coop] minigame : neerzetten geweigerd, straks nog eens");
    }

    void Leave() {
        if (Active() && Now() != State::Leaving)
            End(coop::clock::NowMs());
    }

    bool Invited(Invite& out) {
        if (s_Ask.m_Index < 0 || Active())
            return false;
        const std::uint64_t gone = coop::clock::NowMs() - s_Ask.m_First;
        out = { s_Ask.m_Index, s_Ask.m_From, gone < InviteMs ? static_cast<int>((InviteMs - gone + 999) / 1000) : 0 };
        return true;
    }

    void Answer(bool join) {
        if (Now() == State::Finished) {
            s_Choice.store(join ? 1 : -1, std::memory_order_release);
            return;
        }
        if (s_Ask.m_Index < 0 || Active())
            return;
        const Ask ask = s_Ask;
        s_Ask = {};
        if (join && !CanPlay(ask.m_Index)) {
            Say(s_Reason);
            join = false;
        }
        if (join) {
            Begin(ask.m_Index, false, true, ask.m_Run, coop::clock::NowMs());
            return;
        }
        s_Refused = s_Run = ask.m_Run;
        s_Round = 1;
        s_Started = false;
        s_Index.store(ask.m_Index, std::memory_order_release);
        Tell(Phase::No);
        Logging.Log("[botw-coop] minigame : wij zeggen nee tegen J%d", ask.m_From);
    }

    int Results(Result (&out)[MaxResults]) {
        if (Now() < State::Playing || Now() > State::Finished)
            return 0;
        Line lines[MaxResults];
        int n = 0;
        lines[n++] = { 0, 0, s_Ms, Score(), s_Done, false };
        n = s_Standing.Add(lines, n);
        const bool points = Shooting();
        if (points)
            minigame_archery::RankPoints(lines, n);
        else
            Rank(lines, n);
        for (int i = 0; i < n; i++) {
            const Line& l = lines[i];
            out[i] = { l.m_Id, l.m_Place, l.m_Ms, l.m_Gate, s_Course->m_Count, points, l.m_Done, l.m_Gone, l.m_Id == 0 && s_Done && s_Record };
        }
        return n;
    }

    bool ByPoints(int index) { return index >= 0 && index < GameCount && courses::All[index].m_Way == Way::Shoot; }
    std::uint32_t BestMs(int index) { return index >= 0 && index < GameCount && !ByPoints(index) ? s_Best[index] : 0; }
    int BestPoints(int index) { return ByPoints(index) ? s_BestPoints[index] : 0; }

    void OnFrame() {
        minigame_guard::OnFrame();
        TakeBoard();
        const std::uint64_t now = coop::clock::NowMs();
        Hear(now);
        if (Active())
            Step(now);
        KeepCover();
        const State state = Now();
        s_Locked = state != State::Off && (s_Locked || (state >= State::Ready && state < State::Leaving));
        minigame_lock::OnFrame(s_Locked, !s_Locked || s_Course->m_Way == Way::Fly);
        minigame_sky::OnFrame();
        minigame_signs::OnFrame();
        s_LastFrame = now;
    }

    static void HearBest(const char* line) {
        static Board s_Mine;
        char game[24];
        Best b;
        if (std::strcmp(line, "MBEST -") == 0)
            for (Best& old : s_Mine.m_Best)
                old = {};
        else if (!ReadBest(line, game, b))
            return;
        else
            for (int i = 0; i < GameCount; i++)
                if (std::strcmp(Games[i].m_Id, game) == 0)
                    s_Mine.m_Best[i] = b;
        s_Mine.m_Version++;
        s_BoardIn.Store(s_Mine);
    }

    bool OnLine(const char* line) {
        if (std::strncmp(line, "MBEST ", 6) == 0) {
            HearBest(line);
            return true;
        }
        if (minigame_archery::OnLine(line))
            return true;
        if (std::strncmp(line, "MGO ", 4) == 0) {
            if (together::Go go; together::ReadGo(line, coop::clock::NowMs(), go)) {
                s_GoIn.Store(go);
                Logging.Log("[botw-coop] minigame : START van de server over %lu ms (partij %u, ronde %d)", go.m_At - coop::clock::NowMs(),
                    static_cast<unsigned>(go.m_Run), go.m_Round);
            }
            return true;
        }
        if (std::strncmp(line, "MGAME ", 6) != 0)
            return false;
        Heard h;
        const std::uint32_t head = s_Head.load(std::memory_order_relaxed), next = (head + 1) % QueueSize;
        if (Read(line, h.m_From, h.m_Status) && next != s_Tail.load(std::memory_order_acquire)) {
            s_Queue[head] = h;
            s_Head.store(next, std::memory_order_release);
        }
        return true;
    }

    /* Bij elke verandering, en anders twee keer per seconde. Een nee of een afscheid nog drie seconden lang. */
    int TakeLines(char* out, int cap) {
        static Status s_Last;
        static std::uint64_t s_SentAt = 0, s_ChangedAt = 0;
        Status s;
        if (!coop::config::g_Minigames || !s_Out.TryLoad(s) || s.m_Phase == Phase::None)
            return 0;
        if (const int n = minigame_archery::TakeLines(out, cap); n > 0)
            return n;
        const std::uint64_t now = coop::clock::NowMs();
        if (s.m_Run != s_Last.m_Run || s.m_Round != s_Last.m_Round || s.m_Phase != s_Last.m_Phase || s.m_Gate != s_Last.m_Gate)
            s_ChangedAt = now;
        else if (now - s_SentAt < 500 || ((s.m_Phase == Phase::Gone || s.m_Phase == Phase::No) && now - s_ChangedAt > 3000))
            return 0;
        const int n = Write(s, out, cap);
        if (n > 0) {
            s_Last = s;
            s_SentAt = now;
        }
        return n;
    }

#ifdef COOP_REMOTE_PAD
    /* Voor ontsnapproef.sh : 34 over de rand, 35 een save laden zoals het menu doet, 36 knoppen weer door laten (dan weigert alleen het spel),
       37 dood, 38 hoeveel nee, 39 twee wielen stamina in de testpartij. */
    static void DebugEscape(int code) {
        coop::game::PlayerState st;
        if (code == 34 && coop::game::ReadPlayer(st)) {
            const float yaw = s_Course != nullptr ? s_Course->m_Yaw : 0.0f;
            static int s_Side = 0;                     /* om en om : opzij, erboven, achter de start */
            const int side = s_Side++ % 3;
            const float* from = side == 2 && s_Course != nullptr ? s_Course->m_Start : st.m_Pos;
            const float aside = side == 0 ? 24.0f : 0.0f, back = side == 2 ? 24.0f : 0.0f;
            coop::warp::PlaceAt(from[0] + std::cos(yaw) * aside - std::sin(yaw) * back, from[1] + (side == 1 ? 60.0f : 2.0f),
                from[2] - std::sin(yaw) * aside - std::cos(yaw) * back, "minigame test eruit");
        } else if (code == 35) {
            const int slot = coop::saves::ReadEvents().m_CommittedSlot;
            Logging.Log("[botw-coop] minigame (test) : save %d laden : %s", slot, coop::game::RequestLoad(slot) ? "gevraagd" : "GEWEIGERD");
        } else if (code == 36) {
            static bool s_Open = false;
            minigame_lock::DebugOpenPad(s_Open = !s_Open);
            Logging.Log("[botw-coop] minigame (test) : knoppen %s", s_Open ? "gaan door naar het spel" : "weer dicht");
        } else if (code == 37)
            coop::game::TestDie();
        else if (code == 38)
            minigame_lock::DebugTell();
        else if (code == 39)
            coop::game::SetPlayerVitals(12, 2000.0f);
    }

    bool DebugCommand(int code) {
        if (code < 0 || code >= 100)
            return false;
        coop::config::g_Minigames = true;
        Logging.Log("[botw-coop] minigame (test) : opdracht %d", code);
        if (code < 20) {
            constexpr Way Ways[] = { Way::Slide, Way::Slide, Way::Fly, Way::Climb, Way::Shoot };
            const bool old = code % 10 >= 5;
            int index = 0;
            while (index < GameCount && (courses::All[index].m_Way != Ways[code % 5] || (old ? courses::All[index].m_Own != nullptr : !Offered(index))))
                index++;
            if (!Start(index, code < 10))
                Logging.Log("[botw-coop] minigame (test) : start geweigerd (%s)", Reason());
        } else if (code == 20)
            Restart();
        else if (code == 21)
            ToCheckpoint();
        else if (code == 22)
            Leave();
        else if (code == 23 || code == 24)
            Answer(code == 23);
        else if (code == 32 || code == 33)
            coop::game::TestVitals(code == 33);
        else if (code >= 34 && code <= 39)
            DebugEscape(code);
        else if (minigame_signs::DebugCommand(code))
            return true;
        else if (code == 29) {
            /* Welk uiterlijk werkt los van zijn eigen plek in het spel ? Elke keer het volgende, daarna weer gewoon. */
            static const char* const Looks[] = { "DLC_ChallengeChainRing", "FldObj_SecretBaseFlag_A_01", "FldObj_FlagLarge_A_02", "FidObj_TorchStandOn_A_01", nullptr };
            static int s_Look = 0;
            s_TestLook = Looks[s_Look];
            s_Look = (s_Look + 1) % 5;
            RemoveGates();
            Logging.Log("[botw-coop] minigame (test) : poorten nu %s", s_TestLook != nullptr ? s_TestLook : "gewoon");
        } else if (code >= 40 && Shooting())
            minigame_archery::DebugCommand(code - 40);
        else if (code >= 40 && Now() == State::Playing && code - 40 < s_Course->m_Count) {
            /* 6 m voor een poort, kijkend erdoorheen : dan alleen nog vooruit lopen. Zweven : 25 m ervoor en 16 m hoger. Klimmen : erop. */
            const bool fly = s_Course->m_Way == Way::Fly, climb = s_Course->m_Way == Way::Climb;
            const float yaw = YawAt(*s_Course, code - 40), back = fly ? 25.0f : climb ? 0.0f : 6.0f;
            const float* p = s_Course->m_Gates[code - 40].m_Pos;
            if (coop::warp_rules::Climbing(coop::anim_state::Local()))
                s_PressDrop.Set(coop::clock::NowMs(), 150);
            if (coop::warp::PlaceAt(p[0] - std::sin(yaw) * back, p[1] + (fly ? 16.0f : climb ? 1.5f : 5.0f), p[2] - std::cos(yaw) * back, "minigame test")) {
                coop::warp::Turn(yaw);
                LookAt(yaw);
            }
            s_Runner.Placed();
            InAir(true);
        }
        return true;
    }
#endif

}
