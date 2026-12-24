#include "tpa.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "session.hpp"
#include "transfers.hpp"
#include "warp.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstdint>
#include <cstdio>

using coop::config::Tr;

namespace coop::tpa {

    namespace {

        constexpr std::uint64_t ButtonStickR = 0x20;  /* nn::hid : bit 5 */
        constexpr std::uint64_t ReplayMs = 120;
        /* Bij de ontvanger vervalt de vraag iets eerder dan bij de vrager, zodat een laat "ja" nooit aankomt bij iemand die
           zelf al "geen antwoord" heeft gemeld. */
        constexpr std::uint64_t RequestLifeMs = 135000;
        constexpr std::uint64_t IncomingLifeMs = 125000;
        constexpr std::uint64_t ShowAgainMs = 8000;    /* banner weg (ander bericht, laden) : opnieuw */

        struct Pending {
            int m_From = 0;   /* inkomend : afzender ; uitgaand : partner aan wie we het vroegen */
            int m_Kind = 0;   /* 0 = geen */
            std::uint64_t m_Until = 0;
            std::uint64_t m_Since = 0, m_ShowAt = 0;  /* inkomend : ontvangen, volgende keer tonen */
            bool m_Seen = false;                      /* inkomend : banner stond in beeld */
        };
        Pending s_In;   /* vraag van de partner aan ons */
        Pending s_Out;  /* onze vraag aan de partner */
        std::uint32_t s_SeenRequest = 0, s_SeenAnswer = 0;

        /* Speldraad -> netwerkdraad : wat we met de sticks doen (TPH). Vol : vervalt, het is alleen voor het logboek. */
        constexpr std::uint32_t ReportSlots = 16;
        std::uint32_t s_Reports[ReportSlots] = {};
        std::atomic<std::uint32_t> s_ReportHead { 0 }, s_ReportTail { 0 };

        void Report(int side, ReportState state, std::uint64_t ms) {
            const auto head = s_ReportHead.load(std::memory_order_relaxed);
            if (coop::session::g_Remote.Id() == 0 || head - s_ReportTail.load(std::memory_order_acquire) >= ReportSlots)
                return;
            s_Reports[head % ReportSlots] = static_cast<std::uint32_t>(side) << 24 | static_cast<std::uint32_t>(state) << 20
                                          | static_cast<std::uint32_t>(ms < 600000 ? ms : 600000);
            s_ReportHead.store(head + 1, std::memory_order_release);
        }

        const char* KindName(int kind) { return kind == Here ? "tpahere" : "tpa"; }

        void Say(const char* format, int peer, int tag = coop::notify::TagNone) {
            char msg[96];
            std::snprintf(msg, sizeof(msg), format, coop::net_probe::Name(peer).c);
            coop::notify::Post(msg, tag);
        }

        /* De vraag van de partner is afgehandeld (antwoord, verlopen, ingetrokken, partner weg) : de banners die nog
           in de wachtrij staan gaan weg en worden niet herhaald. */
        void ClearIncoming(const char* why) {
            if (s_In.m_Kind == 0)
                return;
            Logging.Log("[botw-coop] teleport : vraag %s van J%d %s", KindName(s_In.m_Kind), s_In.m_From, why);
            s_In = Pending {};
            g_OpenQuestion.store(0, std::memory_order_relaxed);
            coop::notify::Cancel(coop::notify::TagTpaIn);
        }

        void ClearOutgoing(const char* why) {
            if (s_Out.m_Kind == 0)
                return;
            Logging.Log("[botw-coop] teleport : onze vraag %s aan J%d %s", KindName(s_Out.m_Kind), s_Out.m_From, why);
            s_Out = Pending {};
            coop::notify::Cancel(coop::notify::TagTpaOut);
        }

        void Ask(int kind) {
            const int peer = coop::session::g_Remote.Id();
            if (peer == 0) {
                coop::notify::Post(Tr("Teleport: geen partner online", "Teleport: no partner online"), coop::notify::TagNoPartner);
                return;
            }
            const std::uint64_t now = coop::clock::NowMs();
            if (s_Out.m_Kind != 0 && now < s_Out.m_Until) {
                if (s_Out.m_Kind != kind || s_Out.m_From != peer) {
                    Say(Tr("Wacht op antwoord van %s", "Waiting for %s to answer"), s_Out.m_From);
                    return;
                }
                /* Dezelfde stick nog eens lang : vraag intrekken. Nog niet verzonden : gewoon niet verzenden ; anders
                   TPR 0 van de vrager (een plugin die de vraag kent, laat hem dan vallen ; een oudere negeert het). */
                if (g_OutRequest.exchange(0, std::memory_order_acq_rel) == 0) {
                    g_OutAnswerTo.store(peer, std::memory_order_relaxed);
                    g_OutAnswer.store(1, std::memory_order_release);
                }
                ClearOutgoing("ingetrokken");
                Say(Tr("Vraag aan %s ingetrokken", "Request to %s withdrawn"), peer);
                return;
            }
            s_Out = Pending { .m_From = peer, .m_Kind = kind, .m_Until = now + RequestLifeMs };
            g_OutRequestTo.store(peer, std::memory_order_relaxed);
            g_OutRequest.store(kind, std::memory_order_release);
            Say(kind == Here ? Tr("Gevraagd aan %s: kom je naar mij?", "Asked %s: will you come to me?")
                    : Tr("Gevraagd aan %s: mag ik naar je toe?", "Asked %s: can I come to you?"), peer, coop::notify::TagTpaOut);
            Logging.Log("[botw-coop] teleport : %s gevraagd aan J%d", KindName(kind), peer);
        }

        void ShowQuestion(std::uint64_t now) {
            s_In.m_ShowAt = now + ShowAgainMs;
            coop::notify::Cancel(coop::notify::TagTpaIn); /* restje van de vorige keer : de knoppen horen als laatste */
            Say(s_In.m_Kind == Here ? Tr("%s vraagt: kom je naar mij?", "%s asks: will you come to me?")
                    : Tr("%s wil naar je toe teleporteren", "%s wants to teleport to you"), s_In.m_From, coop::notify::TagTpaIn);
            /* Deze tweede blijft staan (notify.cpp, HoldOpen). */
            coop::notify::Post(Tr("Houd ingedrukt: links = ja, rechts = nee", "Hold a stick in: left = yes, right = no"),
                coop::notify::TagTpaIn);
        }

        void Answer(bool yes) {
            g_OutAnswerTo.store(s_In.m_From, std::memory_order_relaxed);
            g_OutAnswer.store(yes ? 2 : 1, std::memory_order_release);
            ClearIncoming(yes ? "geaccepteerd" : "geweigerd");
        }

    }

    bool HasIncoming() {
        return s_In.m_Kind != 0 && coop::clock::NowMs() < s_In.m_Until;
    }

    bool OnHoldLeft(bool invite) {
        if (HasIncoming()) {
            const int kind = s_In.m_Kind;
            const int from = s_In.m_From;
            Answer(true);
            if (kind == Here)
                return false;  /* de partner vroeg ons te komen : gewone teleport (rijdend wacht warp.cpp tot we afstappen) */
            Say(Tr("Ja gezegd: %s komt naar je toe", "Said yes: %s is coming to you"), from);
            return true;
        }
        if (invite || !coop::config::g_TpConsent || !coop::session::g_Remote.IsActive())
            return false;
        Ask(ToPartner);
        return true;
    }

    std::uint64_t FilterPad(std::uint64_t buttons) {
        static std::uint64_t s_ReplayUntil = 0;
        static coop::HoldButton s_Stick;
        const std::uint64_t now = coop::clock::NowMs();
        const auto event = s_Stick.Feed((buttons & ButtonStickR) != 0, now);
        NoteHold(Right, event, s_Stick);
        if (event == coop::HoldButton::Event::Released && !s_Stick.Fired())
            s_ReplayUntil = now + ReplayMs;
        if (event == coop::HoldButton::Event::Fired) {
            if (coop::transfers::AnswerHeld(false)) {
                /* Nee op een aangeboden voorwerp (transfers.cpp). */
            } else if (HasIncoming()) {
                const int from = s_In.m_From;
                Answer(false);
                Say(Tr("Nee gezegd tegen %s", "Said no to %s"), from);
            } else {
                Ask(Here);
            }
        }
        return !s_Stick.Active() && now < s_ReplayUntil ? buttons | ButtonStickR : buttons & ~ButtonStickR;
    }

    void NoteHold(Side side, coop::HoldButton::Event event, const coop::HoldButton& button) {
        using Event = coop::HoldButton::Event;
        const bool longer = button.HeldMs() >= coop::HoldButton::LongMs;
        const bool showing = button.Active() && !button.Fired() && longer;
        const int percent = showing ? static_cast<int>(button.HeldMs() * 100 / coop::HoldButton::HoldMs) : 0;
        if (showing || g_Holding.load(std::memory_order_relaxed) / 1000 == side)
            g_Holding.store(showing ? side * 1000 + percent : 0, std::memory_order_relaxed);
        const bool broken = event == Event::Released && !button.Fired() && longer;
        if (event != Event::Long && event != Event::Fired && !broken)
            return;
        const char* stick = side == Left ? "linker" : "rechter";
        const char* question = HasIncoming() ? " (vraag open)" : "";
        const auto held = static_cast<unsigned long>(button.HeldMs());
        if (event == Event::Long)
            Logging.Log("[botw-coop] teleport : %s stick vasthouden begonnen%s", stick, question);
        else if (event == Event::Fired)
            Logging.Log("[botw-coop] teleport : %s stick lang genoeg vastgehouden, %lu ms%s", stick, held, question);
        else
            Logging.Log("[botw-coop] teleport : %s stick vasthouden afgebroken na %lu ms%s", stick, held, question);
        Report(side, event == Event::Long ? HoldStarted : event == Event::Fired ? HoldDone : HoldBroken, held);
    }

    bool HoldText(char* out, std::size_t cap) {
        const int holding = g_Holding.load(std::memory_order_relaxed);
        if (holding == 0)
            return false;
        char bar[11] = {};
        for (int i = 0; i < 10; i++)
            bar[i] = i < holding % 1000 / 10 ? '|' : '.';
        const char* what = g_OpenQuestion.load(std::memory_order_relaxed) == 0 && !coop::transfers::OfferAnswerable() ? Tr("Houden", "Holding")
                         : holding / 1000 == Left ? Tr("Ja: houden", "Yes: holding") : Tr("Nee: houden", "No: holding");
        std::snprintf(out, cap, "%s %s", what, bar);
        return true;
    }

    void OnReport(int from, int side, int state, int ms) {
        if (state == QuestionShown)
            Logging.Log("[botw-coop] teleport : onze vraag staat bij J%d in beeld (na %d ms)", from, ms);
        else
            Logging.Log("[botw-coop] teleport : J%d, %s stick %s (%d ms)", from, side == Left ? "linker" : "rechter",
                state == HoldStarted ? "vasthouden begonnen" : state == HoldDone ? "lang genoeg vastgehouden"
                    : "vasthouden afgebroken", ms);
    }

    bool TakeReport(int& side, int& state, int& ms) {
        const auto tail = s_ReportTail.load(std::memory_order_relaxed);
        if (tail == s_ReportHead.load(std::memory_order_acquire))
            return false;
        const std::uint32_t r = s_Reports[tail % ReportSlots];
        s_ReportTail.store(tail + 1, std::memory_order_release);
        side = static_cast<int>(r >> 24), state = static_cast<int>(r >> 20 & 0xf), ms = static_cast<int>(r & 0xfffff);
        return true;
    }

    void OnFrame() {
        const std::uint64_t now = coop::clock::NowMs();
        const int peer = coop::session::g_Remote.Id();
        /* Partner weg of een andere partner : open vragen vervallen, ook wat nog niet verzonden is. */
        static int s_Peer = 0;
        if (peer != s_Peer) {
            const bool left = s_Peer != 0;
            s_Peer = peer;
            /* Een vraag kan er eerder zijn dan de eerste positie van de vrager (peer nog 0) : die blijft dan staan. */
            const bool dropIn = s_In.m_Kind != 0 && s_In.m_From != peer, dropOut = s_Out.m_Kind != 0 && s_Out.m_From != peer;
            /* Ook een antwoord dat net niet meer weg kon : anders krijgt zijn volgende vraag dat oude "ja". */
            if (left || dropIn || dropOut) {
                g_OutRequest.store(0, std::memory_order_release);
                g_OutAnswer.store(0, std::memory_order_release);
            }
            if (dropIn)
                ClearIncoming("vervallen : partner weg");
            if (dropOut)
                ClearOutgoing("vervallen : partner weg");
        }
        if (const std::uint32_t seq = g_InRequestSeq.load(std::memory_order_acquire); seq != s_SeenRequest) {
            s_SeenRequest = seq;
            const int from = g_InRequestFrom.load(std::memory_order_relaxed);
            const int kind = g_InRequestKind.load(std::memory_order_relaxed);
            if ((from == peer || peer == 0) && (kind == ToPartner || kind == Here)) {
                if (s_In.m_Kind == kind && s_In.m_From == from && now < s_In.m_Until) {
                    /* Zelfde vraag nog eens (opnieuw verzonden) : niet nog eens tonen. */
                    Logging.Log("[botw-coop] teleport : %s van J%d nog eens ontvangen, al open : genegeerd", KindName(kind), from);
                } else {
                    ClearIncoming("vervangen door een nieuwe vraag");
                    s_In = Pending { .m_From = from, .m_Kind = kind, .m_Until = now + IncomingLifeMs, .m_Since = now };
                    g_OpenQuestion.store(kind, std::memory_order_relaxed);
                    ShowQuestion(now);
                    Logging.Log("[botw-coop] teleport : %s ontvangen van J%d, %lu s geldig", KindName(kind), from, IncomingLifeMs / 1000);
                }
            } else {
                Logging.Log("[botw-coop] teleport : %s van J%d genegeerd (onze partner is J%d)", KindName(kind), from, peer);
            }
        }
        if (const std::uint32_t seq = g_InAnswerSeq.load(std::memory_order_acquire); seq != s_SeenAnswer) {
            s_SeenAnswer = seq;
            const int from = g_InAnswerFrom.load(std::memory_order_relaxed);
            const bool yes = g_InAnswerYes.load(std::memory_order_relaxed) != 0;
            if (s_Out.m_Kind != 0 && from == s_Out.m_From && now < s_Out.m_Until) {
                const int kind = s_Out.m_Kind;
                Logging.Log("[botw-coop] teleport : antwoord van J%d op %s : %s", from, KindName(kind), yes ? "ja" : "nee");
                ClearOutgoing("beantwoord");
                if (!yes)
                    Say(Tr("%s zegt nee", "%s said no"), from);
                else if (kind == ToPartner) {
                    Say(Tr("%s zegt ja: je teleporteert erheen", "%s said yes: teleporting to them"), from);
                    coop::warp::RequestJoinPartner();
                } else {
                    Say(Tr("%s zegt ja: blijf op de grond", "%s said yes: stay on the ground"), from);
                }
            } else if (s_In.m_Kind != 0 && from == s_In.m_From && !yes) {
                /* TPR 0 van wie ons iets vroeg, zonder open vraag van ons : de vrager trok zijn vraag in. */
                const int asker = s_In.m_From;
                ClearIncoming("ingetrokken door de vrager");
                Say(Tr("%s trok de teleportvraag in", "%s withdrew the teleport request"), asker);
            } else {
                Logging.Log("[botw-coop] teleport : antwoord van J%d (%s) zonder open vraag : genegeerd", from, yes ? "ja" : "nee");
            }
        }
        if (s_Out.m_Kind != 0 && now >= s_Out.m_Until) {
            const int to = s_Out.m_From;
            g_OutRequest.store(0, std::memory_order_release);  /* nooit meer verzonden na een herverbinding */
            ClearOutgoing("verlopen");
            Say(Tr("Geen antwoord van %s", "No answer from %s"), to);
        }
        if (s_In.m_Kind != 0 && now >= s_In.m_Until)
            ClearIncoming(s_In.m_Seen ? "verlopen zonder antwoord" : "verlopen, banner nooit in beeld geweest");
        if (s_In.m_Kind != 0) {
            if (coop::notify::IsShowing(coop::notify::TagTpaIn)) {
                if (!s_In.m_Seen) {
                    Logging.Log("[botw-coop] teleport : vraag van J%d in beeld na %lu ms", s_In.m_From, now - s_In.m_Since);
                    Report(0, QuestionShown, now - s_In.m_Since);
                }
                s_In.m_Seen = true;
                s_In.m_ShowAt = now + ShowAgainMs;
            } else if (now >= s_In.m_ShowAt) {
                ShowQuestion(now);
            }
        }
    }

}
