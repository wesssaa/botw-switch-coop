#include "minigame_signs.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "flags.hpp"
#include "game.hpp"
#include "minigame.hpp"
#include "minigame_courses.hpp"
#include "minigame_ramp.hpp"
#include "minigame_sign_rules.hpp"
#include "key_icons.hpp"
#include "minigame_sign_text.hpp"
#include "notify.hpp"
#include "warp.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cmath>
#include <cstring>

/* Zie minigame_signs.hpp. Nog niet in het spel gezien. */
namespace coop::minigame_signs {

    namespace {
        using coop::config::Tr;
        using coop::minigame::State;
        namespace courses = coop::minigame_courses;
        namespace rules = coop::minigame_rules;

        /* Plekken op de grond, uit de hoogtekaart (tools\bordplek.py). Onze eigen banen brengen ze zelf mee (Own). Een baan zonder plekken
           krijgt ze naast de start op de hoogte van de start, en geen spelleider bij de finish. */
        struct Ground { const char* m_Id; rules::Spots m_Spots; };
        constexpr Ground Places[] = {
            { "surf1", { { -3049.0f, 676.4f, -3223.0f }, { -3049.0f, 676.8f, -3210.5f }, { -3737.9f, 404.1f, -3385.6f } } },
            { "surf3", { { -3549.0f, 395.2f, -3149.4f }, { -3536.6f, 397.6f, -3147.6f }, { -3716.1f, 235.5f, -2789.1f } } },
            { "glide1", { { -2935.9f, 358.2f, -1557.4f }, { -2928.1f, 360.4f, -1567.2f }, { -3091.8f, 9.3f, -868.4f } } }, /* onder de finish */
            { "climb1", { { -3094.6f, 583.1f, -3328.4f }, { -3082.7f, 586.7f, -3332.3f }, { -3033.0f, 681.8f, -3236.9f } } },
            { "boog1", { { 1684.5f, 141.1f, 1648.8f }, { 1678.2f, 140.2f, 1637.9f }, {} } },   /* zonder poorten blijft hij bij de start */
        };

        constexpr const char Board[] = "FldObj_SignboardWood_A_01";
        /* Selmie, een Rito, een reiziger en de bogenmaker van de Rito : hun uiterlijk, niet hun opdracht. */
        constexpr const char* const Hosts[] = { "Npc_IceVillage011", "Npc_Minigame_BirdMan001", "Npc_MiniGame_Crosscountry", "Npc_HighMountain009" };

        constexpr float TalkM = 2.6f;                  /* zo dichtbij telt A, ook als het spel zelf niets aanbiedt */
        constexpr float WaitM = 3.0f;                  /* zo dichtbij wacht het aftellen */
        constexpr std::uint64_t OpenMs = 400;          /* zo lang mag het venster erover doen om open te gaan */
        constexpr std::uint64_t PauseMs = 900;         /* na het sluiten : dezelfde A opent hem niet opnieuw */
        constexpr std::uint64_t LongestMs = 120000;    /* noodrem : daarna doen de knoppen het weer */

        enum Who : int { Sign, Host, WhoCount };
        enum class Spot : int { None, Start, End };

        struct Own {
            coop::game::ActorHandle m_Handle;
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0;
            Spot m_Spot = Spot::None;
            float m_Pos[3] = {};
            std::uint64_t m_Ms = 0;                    /* aangevraagd op */
        };
        Own s_Own[WhoCount];

        /* Waarom staat hij er (nog) niet ? Elke reden een keer in het logboek, als het langer dan vijf seconden duurt. */
        enum class Why : int { Stands, NotNow, TooFar, NoGround, Refused, Loading, Failed, Gone };
        struct Watch { Why m_Why = Why::NotNow; std::uint64_t m_Since = 0; bool m_Told = false; Spot m_Spot = Spot::None; int m_Asked = 0; };
        Watch s_Watch[WhoCount];
        constexpr int MaxAsks = 3;
        constexpr float ReachM = 120.0f;               /* verder weg bestaat de grond nog niet */
        constexpr std::uint64_t PatienceMs = 5000, RetryMs = 15000;
        std::atomic<std::uintptr_t> s_Actor[WhoCount] {};
        std::atomic<int> s_Want { -1 };                /* het spel vroeg een gebeurtenis voor deze */

        std::atomic<bool> s_Open { false };
        std::atomic<std::uint64_t> s_PressMs { 0 };
        std::atomic<std::uint64_t> s_Buttons { 0 };
        std::uint64_t s_PressSeen = 0, s_OpenedMs = 0, s_ClosedMs = 0;
        char16_t s_Text[TextBytes];

        std::atomic<bool> s_Busy { false };
        bool s_Told = false;                           /* deze ronde al gezegd dat er een bord staat */
        State s_Last = State::Off;
        Chance s_Chance;
        Report s_Report;                               /* laatste ronde van dit spel */
        int s_ReportOf = -1;

        const char* Name(int who) { return who == Sign ? "bord" : "spelleider"; }

        const rules::Course* Course(int index) { return index >= 0 && index < courses::Count ? &courses::All[index] : nullptr; }

        const rules::Spots* Table(const rules::Course& c) {
            if (c.m_Own != nullptr)
                return &c.m_Own->m_Spots;
            for (const Ground& g : Places)
                if (std::strcmp(g.m_Id, c.m_Id) == 0)
                    return &g.m_Spots;
            return nullptr;
        }

        /* Kan er iets neergezet worden ? De grond is er in een vierkant rond Link. (26-12-2026 : hier stond de plek van het bord in plaats
           van die van Link, en dat werd nooit waar ; er had dus nog nooit een bord gestaan.) Onze eigen baan is zelf de grond. */
        bool HasGround(const rules::Course& c, const float (&link)[3]) {
            return c.m_Own != nullptr ? coop::minigame_ramp::Now() == coop::minigame_ramp::Step::Ready : coop::game::IsTerrainReady(link);
        }

        /* Vragen mag bij onze eigen baan al samen met de eerste stukken, onder het laadscherm. (26-12-2026 : pas daarna gevraagd stonden ze
           achter de hele baan in de rij, en kwamen ze na 15 s, toen het aftellen al liep.) Neerzetten pas als de baan er ligt. */
        bool MayAskFor(const rules::Course& c, const float (&link)[3]) {
            const auto step = coop::minigame_ramp::Now();
            return c.m_Own != nullptr ? step == coop::minigame_ramp::Step::Placing || step == coop::minigame_ramp::Step::Ready : HasGround(c, link);
        }

        bool Place(const rules::Course& c, int who, Spot spot, float out[3]) {
            if (const rules::Spots* s = Table(c)) {
                std::memcpy(out, who == Sign ? s->m_Sign : spot == Spot::End ? s->m_End : s->m_Host, 12);
                return true;
            }
            const float side = who == Sign ? -5.5f : 7.0f, s = std::sin(c.m_Yaw), k = std::cos(c.m_Yaw);
            out[0] = c.m_Start[0] + s * 2.0f + k * side;
            out[1] = c.m_Start[1];
            out[2] = c.m_Start[2] + k * 2.0f - s * side;
            return spot == Spot::Start;
        }

        void Remove(int who) {
            Own& o = s_Own[who];
            s_Actor[who].store(0, std::memory_order_release);
            if (o.m_Actor != 0) {
                if (coop::game::IsSameActor(o.m_Actor, o.m_Id))
                    coop::game::DeleteActor(o.m_Actor);
            } else if (o.m_Handle.m_Unit != 0)
                coop::game::CancelActorRequest(o.m_Handle);
            if (o.m_Spot != Spot::None)
                Logging.Log("[botw-coop] minigame bord : %s weg", Name(who));
            o = {};
        }

        const char* WhyText(Why why) {
            static const char* const Texts[] = { "hij staat er", "nu niet nodig", "te ver weg", "de grond is nog niet geladen", "geweigerd door het spel",
                "gevraagd, het spel laadt hem nog", "klaar, maar neerzetten mislukte", "stond er, en is door het spel weggehaald" };
            return Texts[static_cast<int>(why)];
        }

        void Because(int who, Why why, float meters, std::uint64_t now) {
            Watch& w = s_Watch[who];
            if (w.m_Why != why)
                w.m_Why = why, w.m_Since = now, w.m_Told = false;
            if (w.m_Told || why <= Why::NotNow || now - w.m_Since < PatienceMs)
                return;
            w.m_Told = true;
            Logging.Log("[botw-coop] minigame bord : %s staat er niet : %s (%.0f m van Link, %d keer gevraagd)", Name(who), WhyText(why),
                static_cast<double>(meters), w.m_Asked);
        }

        Why WhyNot(const Own& o, Spot spot, float meters) {
            if (o.m_Spot != spot)
                return meters > ReachM ? Why::TooFar : Why::NoGround;
            if (o.m_Actor != 0)
                return coop::game::IsSameActor(o.m_Actor, o.m_Id) ? Why::Stands : Why::Gone;
            return s_Watch[&o - s_Own].m_Why == Why::Failed ? Why::Failed : o.m_Handle.m_Unit != 0 ? Why::Loading : Why::Refused;
        }

        /* true : er is dit beeld iets aangevraagd (een per beeld). */
        bool Keep(const rules::Course& c, int who, Spot spot, const float (&link)[3], std::uint64_t now) {
            Own& o = s_Own[who];
            Watch& w = s_Watch[who];
            float pos[3];
            const bool wanted = spot != Spot::None && Place(c, who, spot, pos);
            const float meters = wanted ? rules::Far(pos, link) : 0.0f;
            const Why why = wanted ? WhyNot(o, spot, meters) : Why::NotNow;
            Because(who, why, meters, now);
            if (w.m_Spot != spot)
                w.m_Spot = spot, w.m_Asked = 0;
            /* Geweigerd, blijft weg of verdwenen : nog eens, hoogstens drie keer. */
            if (o.m_Spot != spot || (wanted && why != Why::Stands && now - o.m_Ms > RetryMs && w.m_Asked < MaxAsks)) {
                Remove(who);
                if (!wanted || meters > ReachM || !MayAskFor(c, link))
                    return false;
                w.m_Asked++;
                o.m_Ms = now;
                const char* name = who == Sign ? Board : Hosts[static_cast<int>(KindOf(c.m_Id, c.m_Way))];
                o.m_Spot = spot;
                std::memcpy(o.m_Pos, pos, sizeof(pos));
                if (!coop::game::RequestCreateActor(name, pos, o.m_Handle, true))
                    Logging.Log("[botw-coop] minigame bord : %s (%s) geweigerd door het spel", Name(who), name);
                return true;
            }
            if (o.m_Actor == 0 && o.m_Handle.m_Unit != 0 && coop::game::GetReadyActor(o.m_Handle) != 0) {
                if (wanted && !HasGround(c, link)) {
                    o.m_Ms = now;                      /* klaar, maar er ligt nog niets onder : vasthouden, niet opnieuw vragen */
                    return false;
                }
                /* Met het gezicht naar wie aankomt : bij de start naar het midden, bij de finish naar de laatste poort. */
                const float* to = spot == Spot::End ? c.m_Gates[c.m_Count - 1].m_Pos : c.m_Start;
                const float yaw = std::atan2(to[0] - o.m_Pos[0], to[2] - o.m_Pos[2]);
                float mtx[12];
                rules::MatrixAt(o.m_Pos, yaw, mtx);
                o.m_Actor = coop::game::ReleaseAndWakeIceBlock(o.m_Handle, mtx);
                o.m_Id = o.m_Actor != 0 ? coop::game::GetActorId(o.m_Actor) : 0;
                o.m_Handle = {};
                if (o.m_Actor == 0)
                    w.m_Why = Why::Failed;
                s_Actor[who].store(o.m_Actor, std::memory_order_release);
                Logging.Log("[botw-coop] minigame bord : %s %s bij de %s (%.1f %.1f %.1f, %.2f rad)", Name(who), o.m_Actor != 0 ? "staat" : "MISLUKT",
                    spot == Spot::End ? "finish" : "start", static_cast<double>(o.m_Pos[0]), static_cast<double>(o.m_Pos[1]),
                    static_cast<double>(o.m_Pos[2]), static_cast<double>(yaw));
            }
            return false;
        }

        /* Kapotgeslagen, of opgeruimd door het spel : dan praat er ook niemand meer. */
        bool Stands(int who) { return s_Own[who].m_Actor != 0 && coop::game::IsSameActor(s_Own[who].m_Actor, s_Own[who].m_Id); }

        /* Komt hij er nog aan ? Geweigerd, mislukt of kapotgeslagen : daar wacht niemand op. */
        bool Coming(int who, Spot spot) {
            const Own& o = s_Own[who];
            return spot != Spot::None && (o.m_Spot != spot || (o.m_Actor == 0 && o.m_Handle.m_Unit != 0));
        }

        float Distance(int who, const float pos[3]) {
            if (!Stands(who))
                return 1.0e6f;
            float at[3];
            coop::game::GetActorPos(s_Own[who].m_Actor, at);
            return rules::Far(at, pos);
        }

        void Note(int index) {
            coop::minigame::Result r[coop::minigame::MaxResults];
            const int n = coop::minigame::Results(r);
            Report now;
            now.m_Players = n;
            now.m_BestMs = coop::minigame::BestMs(index);
            now.m_BestPoints = coop::minigame::BestPoints(index);
            for (int i = 0; i < n; i++) {
                if (r[i].m_Id != 0)
                    continue;
                now.m_OutOfTime = r[i].m_TimeMs == rules::NoTime;
                now.m_Finished = r[i].m_Done && !now.m_OutOfTime;
                now.m_TimeMs = r[i].m_TimeMs;
                now.m_Place = r[i].m_Place;
                now.m_Points = r[i].m_Points ? r[i].m_Gate : 0;
                now.m_Record = r[i].m_Best;
            }
            s_Report = now;
            s_ReportOf = index;
        }

        void Speak(int who, int index, bool after, std::uint64_t now) {
            const rules::Course& c = courses::All[index];
            const Kind kind = KindOf(c.m_Id, c.m_Way);
            const bool english = coop::config::g_English;
            static char s_Utf8[TextBytes];
            if (who == Sign)
                std::snprintf(s_Utf8, sizeof(s_Utf8), "%s", SignText(kind, english));
            else {
                if (after)
                    Note(index);
                Report r = s_ReportOf == index ? s_Report : Report {};
                r.m_BestMs = coop::minigame::BestMs(index);
                r.m_BestPoints = coop::minigame::BestPoints(index);
                HostText(kind, r, after, english, s_Utf8, sizeof(s_Utf8));
            }
            static char s_Own[TextBytes];
            coop::key_icons::FillPages(s_Utf8, LineChars, PageLines, s_Own, sizeof(s_Own));
            const std::uint32_t length = ToGameText(s_Own, s_Text, TextBytes);
            if (coop::notify::OpenDialogue(s_Text, length)) {
                s_OpenedMs = now;
                s_Open.store(true, std::memory_order_release);
                Logging.Log("[botw-coop] minigame bord : %s, venster open (%u tekens%s)", Name(who), static_cast<unsigned>(length), after ? ", na afloop" : "");
                return;
            }
            s_ClosedMs = now;
            Logging.Log("[botw-coop] minigame bord : %s, het tekstvenster kon niet open", Name(who));
            coop::notify::Post(Tr("Kan nu niet, probeer het zo nog eens", "Not possible now, try again soon"), coop::notify::TagMinigame);
        }

        /* Openstaand venster volgen. true : er staat er een. */
        bool Follow(std::uint64_t now) {
            if (!s_Open.load(std::memory_order_acquire))
                return false;
            const std::uint64_t since = now - s_OpenedMs;
            if (since < OpenMs || (since < LongestMs && coop::notify::IsDialogueOpen()))
                return true;
            s_Open.store(false, std::memory_order_release);
            s_ClosedMs = now;
            Logging.Log("[botw-coop] minigame bord : venster dicht na %lu ms%s", static_cast<unsigned long>(since), since >= LongestMs ? " (noodrem)" : "");
            return false;
        }

        void Drop() {
            for (int who = 0; who < WhoCount; who++)
                Remove(who);
            s_Busy.store(false, std::memory_order_release);
            s_Want.store(-1, std::memory_order_relaxed);
        }
    }

    void Forget() {
        for (int who = 0; who < WhoCount; who++) {
            s_Actor[who].store(0, std::memory_order_release);
            if (s_Own[who].m_Actor == 0 && s_Own[who].m_Handle.m_Unit != 0)
                coop::game::CancelActorRequest(s_Own[who].m_Handle);
            s_Own[who] = {};
        }
        s_Open.store(false, std::memory_order_release);
        s_Busy.store(false, std::memory_order_release);
        s_Want.store(-1, std::memory_order_relaxed);
    }

    void OnFrame() {
        const State state = coop::minigame::Now();
        const State last = s_Last;
        s_Last = state;
        if (state == State::Off && last == State::Off && !s_Open.load(std::memory_order_relaxed))
            return;
        coop::game::PlayerState st;
        if (!coop::game::IsWorldReady() || !coop::game::ReadPlayer(st) || st.m_PlayerActor == 0) {
            Forget();
            return;
        }
        const std::uint64_t now = coop::clock::NowMs();
        const bool open = Follow(now);
        const int index = coop::minigame::Current();
        const rules::Course* c = Course(index);
        if (c == nullptr || state < State::Traveling || state == State::Leaving) {
            Drop();
            return;
        }

        coop::minigame::Result r[coop::minigame::MaxResults];
        int gate = 0, gates = 0;
        for (int i = 0, n = coop::minigame::Results(r); i < n; i++)
            if (r[i].m_Id == 0)
                gate = r[i].m_Gate, gates = r[i].m_Gates;

        /* Onderweg naar de start staat er nog niets, behalve op onze eigen baan (MayAskFor) ; na de eerste poort gaan ze daar weg ; voor de laatste poort staat hij bij de finish. */
        const bool racing = state == State::Playing || state == State::Finished;
        const bool stay = c->m_Way == rules::Way::Shoot && state == State::Finished;   /* daar is de start ook de finish */
        const Spot sign = (state == State::Traveling && c->m_Own == nullptr) || (racing && gate >= 1 && !stay) ? Spot::None : Spot::Start;
        const Spot host = racing && gates > 1 && gate >= gates - 1 && Table(*c) != nullptr ? Spot::End : sign;
        if (!Keep(*c, Sign, sign, st.m_Pos, now))
            Keep(*c, Host, host, st.m_Pos, now);

        if (state == State::Finished && last != State::Finished)
            Note(index);
        if (state == State::Traveling)
            s_Told = false;
        if (state == State::Ready && last != State::Ready)
            s_Chance.Begin(now);

        const float toSign = Distance(Sign, st.m_Pos), toHost = Distance(Host, st.m_Pos);
        const int near = toSign <= toHost ? Sign : Host;
        const float d = near == Sign ? toSign : toHost;
        /* Al bezet onderweg : anders horen de anderen in het eerste beeld bij de start dat wij klaar zijn. */
        s_Busy.store(state == State::Traveling || (state == State::Ready && s_Chance.Hold(now, Coming(Sign, sign) || Coming(Host, host), open, d < WaitM)),
            std::memory_order_release);
        if (state == State::Ready && !s_Told && (Stands(Sign) || Stands(Host))) {
            s_Told = true;
            coop::notify::Post(Tr("Uitleg: druk bij het bord op {A}", "How to play: press {A} at the sign"), coop::notify::TagMinigame);
        }

        const int asked = s_Want.exchange(-1, std::memory_order_acq_rel);
        const std::uint64_t press = s_PressMs.load(std::memory_order_acquire);
        const bool pressed = press != s_PressSeen && now - press < 500;
        s_PressSeen = press;
        const bool quiet = state == State::Ready || state == State::Finished;
        if (open || !quiet || now - s_ClosedMs < PauseMs || coop::notify::IsDialogueOpen() || coop::cutscene::IsEventActive() || coop::warp::IsBusy()
            || (coop::game::PauseReasons() & coop::game::PauseMenu) != 0)
            return;
        const std::uint8_t stance = coop::anim_state::Local();
        const bool foot = stance == coop::anim_state::Ground || stance == coop::anim_state::Guard || stance == coop::anim_state::Sneak;
        const int who = asked >= 0 && Stands(asked) ? asked : pressed && foot && d < TalkM ? near : -1;
        if (who < 0)
            return;
        Logging.Log("[botw-coop] minigame bord : %s aangesproken, %s, %.1f m", Name(who), asked == who ? "via het spel" : "met A ernaast",
            static_cast<double>(who == Sign ? toSign : toHost));
        Speak(who, index, state == State::Finished, now);
    }

    bool Busy() { return s_Busy.load(std::memory_order_acquire); }

    bool Refuse(std::uintptr_t actor, const char* event, const char* entry) {
        if (actor == 0)
            return false;
        for (int who = 0; who < WhoCount; who++) {
            if (s_Actor[who].load(std::memory_order_acquire) != actor)
                continue;
            /* Alleen aanspreken opent ons venster ; een roep of een groet van de NPC niet. */
            const bool talk = std::strncmp(entry, "Talk", 4) == 0;
            if (talk)
                s_Want.store(who, std::memory_order_release);
            /* Een NPC die iets wil roepen vraagt dat elk beeld opnieuw : elke soort een keer in het logboek. */
            static std::atomic<std::uint32_t> s_Seen[16] = {};
            const std::uint32_t mark = coop::flags::Crc32(event) * 31u + coop::flags::Crc32(entry) + static_cast<std::uint32_t>(who) + 1u;
            for (auto& seen : s_Seen) {
                std::uint32_t old = 0;
                if (seen.compare_exchange_strong(old, mark, std::memory_order_relaxed)) {
                    Logging.Log("[botw-coop] minigame bord : %s / %s van %s geweigerd%s", event, entry, Name(who), talk ? ", eigen tekst volgt" : "");
                    break;
                }
                if (old == mark)
                    break;
            }
            return true;
        }
        return false;
    }

    bool HoldPads() { return s_Open.load(std::memory_order_acquire); }

    void NoteButtons(std::uint64_t buttons) {
        const std::uint64_t before = s_Buttons.exchange(buttons, std::memory_order_acq_rel);
        if ((buttons & ~before & 1u) != 0)
            s_PressMs.store(coop::clock::NowMs(), std::memory_order_release);
    }

#ifdef COOP_REMOTE_PAD
    bool DebugCommand(int code) {
        if (code != 30 && code != 31)
            return false;
        const int who = code == 30 ? Sign : Host;
        if (!Stands(who)) {
            Logging.Log("[botw-coop] minigame bord (test) : %s staat er niet : %s", Name(who), WhyText(s_Watch[who].m_Why));
            return true;
        }
        /* Aan de kant waar hij naartoe kijkt, 1,8 m ervoor. */
        const rules::Course& c = courses::All[coop::minigame::Current()];
        const Own& o = s_Own[who];
        const float* to = o.m_Spot == Spot::End ? c.m_Gates[c.m_Count - 1].m_Pos : c.m_Start;
        const float yaw = std::atan2(to[0] - o.m_Pos[0], to[2] - o.m_Pos[2]);
        if (coop::warp::PlaceAt(o.m_Pos[0] + std::sin(yaw) * 1.8f, o.m_Pos[1] + 0.8f, o.m_Pos[2] + std::cos(yaw) * 1.8f, "minigame bord test"))
            coop::warp::Turn(yaw + 3.1416f);
        return true;
    }
#endif

}
