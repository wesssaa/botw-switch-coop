#include "moon_sync.hpp"

#include "cutscene.hpp"
#include "enemy_life.hpp"
#include "game.hpp"
#include "moon_rules.hpp"
#include "saves.hpp"
#include "session.hpp"
#include "trees.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

namespace coop::moon_sync {

    namespace {
        using namespace coop::moon_rules;

        bool  s_Behind = false;      /* de relay zei dat wij een bloedmaan missen */
        float s_Timer = 0.0f;        /* timer van de sessie */
        int   s_FlagsBefore = 0;     /* bloedmaanvlaggen op 1 toen dat bericht kwam */
        bool  s_SetOnUnload = false; /* wij vroegen het spel bij het volgende laadscherm te wissen */
        int   s_Calm = 0;
        std::uint64_t s_Frame = 0, s_DeafUntil = 0;

        bool  s_Wiping = false;      /* het spel is nu aan het wissen */
        Wipe  s_Kind = Wipe::Unknown;
        int   s_Passes = 0;          /* nog zoveel leesrondes van flags.cpp tot elke 0 gezien is */
        int   s_Settle = 0;          /* beelden sinds het wissen klaar is */
        bool  s_Settling = false;
        RedDay s_Red;
        int   s_Day = 0;
        coop::flags::Change s_Report {};  /* MOON 2 of 3 die nog weg moet */
        bool  s_ReportWaits = false;

        bool Quiet() {
            return coop::game::IsWorldReady() && coop::game::PauseReasons() == 0 && !coop::cutscene::IsEventActive()
                && !coop::saves::SaveBusy() && !coop::enemy_life::WorldStopped() && !coop::enemy_life::AnyFight();
        }

        /* Timer omlaag en rode dag uit. Waar : staat goed. */
        bool FixClock(const coop::game::WorldState& world, const coop::game::MoonState& moon, float timer) {
            const bool high = world.m_BloodMoonTimer > timer + TimerSlack;
            const bool red = coop::flags::IsBloodyDay();
            if (!high && !red)
                return true;
            if (s_Frame % 15 != 0 || coop::saves::SaveBusy())
                return false;
            if (red && moon.m_RedEnd == 0) /* anders zet het spel hem zelf zo uit */
                coop::flags::SetBloodyDay(false);
            if (high && coop::flags::SetBloodMoonTimerFlag(world.m_BloodMoonTimer, timer))
                coop::game::SetBloodMoonTimerField(timer);
            return false;
        }

        void Take(const Order& order, const coop::game::WorldState& world, const coop::game::MoonState& moon) {
            if (order.m_Kind == 2) {
                s_Timer = order.m_Timer;
                if (s_Behind || s_Wiping || s_Settling || s_Frame < s_DeafUntil)
                    return;
                s_Behind = true;
                s_Calm = 0;
                s_FlagsBefore = coop::flags::CountMoonFlags();
                Logging.Log("[botw-coop] bloedmaan : wij missen die van de sessie, timer %.1f -> %.1f, rode dag %d, %d vlaggen te wissen ; stil, zonder filmpje",
                    static_cast<double>(world.m_BloodMoonTimer), static_cast<double>(s_Timer), coop::flags::IsBloodyDay(), s_FlagsBefore);
            } else if (order.m_Kind == 1 && !s_Behind && !s_Wiping && !s_Settling && coop::game::IsWorldReady() && !coop::saves::SaveBusy()
                       && MayTurnRed(coop::flags::IsBloodyDay(), moon.m_RedEnd != 0, world.m_NumberOfDays, order.m_Day,
                                     coop::flags::QueryLeftPlateau())) {
                const bool ok = coop::flags::SetBloodyDay(true);
                if (ok && world.m_BloodMoonTimer > order.m_Timer + TimerSlack
                    && coop::flags::SetBloodMoonTimerFlag(world.m_BloodMoonTimer, order.m_Timer))
                    coop::game::SetBloodMoonTimerField(order.m_Timer);
                Logging.Log("[botw-coop] bloedmaan : rode dag %d van de sessie hier ook %s, timer %.1f -> %.1f ; vannacht bij allebei het filmpje",
                    order.m_Day, ok ? "gezet" : "GEWEIGERD", static_cast<double>(world.m_BloodMoonTimer), static_cast<double>(order.m_Timer));
            }
        }

        void Finish(std::uint32_t change) {
            s_Settling = false;
            s_Kind = Wipe::Unknown;
            s_DeafUntil = s_Frame + DeafFrames;
            s_Report = { 0, change };
            s_ReportWaits = true;
        }

        /* Het wissen is klaar en flags.cpp heeft alles gelezen. */
        void Settle(const coop::game::WorldState& world, const coop::game::MoonState& moon, bool readable) {
            if (s_Passes > 0)
                return;
            if (s_Kind == Wipe::Real) {
                /* Na slapen zet het spel de timer niet altijd terug. De rode dag dooft het zelf. */
                if (readable && world.m_BloodMoonTimer > TimerSlack && s_Settle++ < SettleMax) {
                    if (s_Frame % 15 == 0 && !coop::saves::SaveBusy() && coop::flags::SetBloodMoonTimerFlag(world.m_BloodMoonTimer, 0.0f))
                        coop::game::SetBloodMoonTimerField(0.0f);
                    return;
                }
                Logging.Log("[botw-coop] bloedmaan : echt, hier net geweest (dag %d), gemeld aan de server", s_Day);
                Finish(coop::flags::Change_MoonReal);
                return;
            }
            /* Pas klaar als de wereld weer staat : een save die intussen geladen is heeft zijn oude vlaggen nog. */
            if (!readable || !coop::game::IsWorldReady())
                return;
            if (!FixClock(world, moon, s_Timer) && s_Settle++ < SettleMax)
                return;
            const int left = coop::flags::CountMoonFlags();
            if (Stuck(s_FlagsBefore, left)) {
                Logging.Log("[botw-coop] bloedmaan : %d van %d vlaggen staan er nog (andere save geladen), straks opnieuw", left, s_FlagsBefore);
                s_Settling = false;
                s_Kind = Wipe::Unknown;
                s_FlagsBefore = left;
                return; /* s_Behind blijft */
            }
            Logging.Log("[botw-coop] bloedmaan : stil bijgewerkt, vlaggen %d -> %d, timer %.1f", s_FlagsBefore, left,
                static_cast<double>(world.m_BloodMoonTimer));
            s_Behind = false;
            Finish(coop::flags::Change_MoonDone);
        }
    }

    bool Clearing() {
        return (s_Wiping || s_Settling) && s_Kind != Wipe::Unknown;
    }

    void OnFlagsRead() {
        if (s_Settling && s_Passes > 0)
            s_Passes--;
    }

    void OnFrame() {
        s_Frame++;
        coop::game::WorldState world;
        coop::game::MoonState moon;
        const bool readable = coop::game::ReadWorld(world) && coop::game::ReadMoonState(world, moon);
        if (!g_Cap.load(std::memory_order_acquire)) {
            /* Oudere relay of geen verbinding : de opdracht komt straks opnieuw als dat nog nodig is. */
            s_Behind = false;
            Order dropped;
            while (g_Orders.Pop(dropped)) { }
        }

        const bool inWorld = readable && coop::game::IsWorldReady();
        if (inWorld) {
            const bool red = coop::flags::IsBloodyDay();
            s_Day = world.m_NumberOfDays;
            s_Red.See(red, moon.m_RedEnd != 0, s_Day);
            g_Red.store(red, std::memory_order_release);
            Order order;
            while (g_Orders.Pop(order))
                Take(order, world, moon);
        }

        const bool wiping = coop::game::IsMoonWiping();
        if (wiping && !s_Wiping) {
            s_Kind = Judge(s_Behind, s_Red.Passed(s_Day));
            s_Red.Done();
            s_Settling = false;
            Logging.Log("[botw-coop] bloedmaan : het spel wist de vlaggen (dag %d, %s, %s)", s_Day,
                s_Kind == Wipe::CatchUp ? "inhalen" : s_Kind == Wipe::Real ? "echte bloedmaan" : "geen bloedmaan",
                inWorld ? "in de wereld" : "laadscherm");
        } else if (!wiping && s_Wiping && s_Kind != Wipe::Unknown) {
            s_Settling = true;
            s_Settle = 0;
            s_Passes = 2; /* de ronde die nu loopt, en een hele */
            coop::trees::OnBloodMoon();
            coop::enemy_life::OnBloodMoon();
        }
        s_Wiping = wiping;

        if (s_Settling)
            Settle(world, moon, readable);
        else if (s_Behind && !s_Wiping && inWorld) {
            /* Eerst de klok : zo komt er vannacht geen eigen filmpje meer, ook als er lang geen rustig moment is. */
            const bool clock = FixClock(world, moon, s_Timer);
            if (!s_SetOnUnload)
                s_SetOnUnload = coop::game::SetMoonResetOnUnload(true);
            s_Calm = Quiet() ? s_Calm + 1 : 0;
            if (clock && s_Calm >= CalmFrames && coop::game::RequestMoonWipe())
                s_Calm = 0;
        }
        /* Gewist (langs welke weg ook) of niet meer nodig : anders wist het volgende laadscherm nog een keer. */
        if (s_SetOnUnload && (!s_Behind || s_Wiping || s_Settling) && coop::game::SetMoonResetOnUnload(false))
            s_SetOnUnload = false;

        if (s_ReportWaits && coop::flags::g_Outgoing.Push(s_Report))
            s_ReportWaits = false;
    }

}
