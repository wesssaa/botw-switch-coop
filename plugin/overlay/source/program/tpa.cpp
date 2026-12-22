#include "tpa.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "session.hpp"
#include "warp.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstdint>
#include <cstdio>

using coop::config::Tr;

namespace coop::tpa {

    namespace {

        constexpr std::uint64_t ButtonStickR = 0x20;  /* nn::hid : bit 5 */
        constexpr std::uint64_t HoldMs = 1500, TapMs = 350, ReplayMs = 120;
        /* Onze vraag wacht 30 s op antwoord ; een vraag van de partner vervalt bij ons al na 25 s, zodat een laat "ja"
           nooit aankomt bij een vrager die zelf al "geen antwoord" heeft gemeld. */
        constexpr std::uint64_t RequestLifeMs = 30000;
        constexpr std::uint64_t IncomingLifeMs = 25000;

        struct Pending {
            int m_From = 0;   /* inkomend : afzender ; uitgaand : partner aan wie we het vroegen */
            int m_Kind = 0;   /* 0 = geen */
            std::uint64_t m_Until = 0;
        };
        Pending s_In;   /* vraag van de partner aan ons */
        Pending s_Out;  /* onze vraag aan de partner */
        std::uint32_t s_SeenRequest = 0, s_SeenAnswer = 0;

        /* Rechter stick (speldraad). */
        std::uint64_t s_PressedSince = 0, s_ReplayUntil = 0;
        bool s_Fired = false;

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
                if (g_OutRequest.exchange(0, std::memory_order_acq_rel) == 0)
                    g_OutAnswer.store(1, std::memory_order_release);
                ClearOutgoing("ingetrokken");
                Say(Tr("Vraag aan %s ingetrokken", "Request to %s withdrawn"), peer);
                return;
            }
            s_Out = Pending { peer, kind, now + RequestLifeMs };
            g_OutRequest.store(kind, std::memory_order_release);
            Say(kind == Here ? Tr("Gevraagd aan %s: kom je naar mij?", "Asked %s: will you come to me?")
                    : Tr("Gevraagd aan %s: mag ik naar je toe?", "Asked %s: can I come to you?"), peer, coop::notify::TagTpaOut);
            Logging.Log("[botw-coop] teleport : %s gevraagd aan J%d", KindName(kind), peer);
        }

        void Answer(bool yes) {
            g_OutAnswer.store(yes ? 2 : 1, std::memory_order_release);
            ClearIncoming(yes ? "geaccepteerd" : "geweigerd");
        }

    }

    bool OnHoldLeft(bool invite) {
        const std::uint64_t now = coop::clock::NowMs();
        if (s_In.m_Kind != 0 && now < s_In.m_Until && s_In.m_From == coop::session::g_Remote.Id()) {
            const int kind = s_In.m_Kind;
            const int from = s_In.m_From;
            if (const std::uint8_t ride = coop::anim_state::Local(); kind == Here && (ride == coop::anim_state::Horse
                || ride == coop::anim_state::Bike || ride == coop::anim_state::Wheelie)) {
                /* Rijdend weigert warp.cpp : nog geen ja sturen, de vraag blijft open tot na het afstappen. */
                coop::notify::Post(Tr("Teleport: stap eerst af", "Teleport: dismount first"));
                return true;
            }
            Answer(true);
            if (kind == Here)
                return false;  /* de partner vroeg ons te komen : gewone teleport */
            Say(Tr("Ja gezegd: %s komt naar je toe", "Said yes: %s is coming to you"), from);
            return true;
        }
        if (invite || !coop::config::g_TpConsent || !coop::session::g_Remote.IsActive())
            return false;
        Ask(ToPartner);
        return true;
    }

    std::uint64_t FilterPad(std::uint64_t buttons) {
        const std::uint64_t now = coop::clock::NowMs();
        if ((buttons & ButtonStickR) == 0) {
            if (s_PressedSince != 0 && !s_Fired && now - s_PressedSince < TapMs)
                s_ReplayUntil = now + ReplayMs;
            s_PressedSince = 0;
            s_Fired = false;
            return now < s_ReplayUntil ? (buttons | ButtonStickR) : buttons;
        }
        if (s_PressedSince == 0)
            s_PressedSince = now;
        if (!s_Fired && now - s_PressedSince >= HoldMs) {
            s_Fired = true;
            if (s_In.m_Kind != 0 && now < s_In.m_Until) {
                const int from = s_In.m_From;
                Answer(false);
                Say(Tr("Nee gezegd tegen %s", "Said no to %s"), from);
            } else {
                Ask(Here);
            }
        }
        return buttons & ~ButtonStickR;
    }

    void OnFrame() {
        const std::uint64_t now = coop::clock::NowMs();
        const int peer = coop::session::g_Remote.Id();
        /* Partner weg of een andere partner : open vragen vervallen, ook wat nog niet verzonden is. */
        static int s_Peer = 0;
        if (peer != s_Peer) {
            s_Peer = peer;
            if (s_In.m_Kind != 0 || s_Out.m_Kind != 0) {
                g_OutRequest.store(0, std::memory_order_release);
                g_OutAnswer.store(0, std::memory_order_release);
            }
            ClearIncoming("vervallen : partner weg");
            ClearOutgoing("vervallen : partner weg");
        }
        if (const std::uint32_t seq = g_InRequestSeq.load(std::memory_order_acquire); seq != s_SeenRequest) {
            s_SeenRequest = seq;
            const int from = g_InRequestFrom.load(std::memory_order_relaxed);
            const int kind = g_InRequestKind.load(std::memory_order_relaxed);
            if (from == peer && (kind == ToPartner || kind == Here)) {
                if (s_In.m_Kind == kind && s_In.m_From == from && now < s_In.m_Until) {
                    /* Zelfde vraag nog eens (opnieuw verzonden) : niet nog eens tonen. */
                    Logging.Log("[botw-coop] teleport : %s van J%d nog eens ontvangen, al open : genegeerd", KindName(kind), from);
                } else {
                    ClearIncoming("vervangen door een nieuwe vraag");
                    s_In = Pending { from, kind, now + IncomingLifeMs };
                    Say(kind == Here ? Tr("%s vraagt: kom je naar mij?", "%s asks: will you come to me?")
                               : Tr("%s wil naar je toe teleporteren", "%s wants to teleport to you"), from, coop::notify::TagTpaIn);
                    coop::notify::Post(Tr("Ja: houd linker stick in. Nee: rechter stick", "Yes: hold left stick. No: right stick"),
                        coop::notify::TagTpaIn);
                    Logging.Log("[botw-coop] teleport : %s ontvangen van J%d", KindName(kind), from);
                }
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
                    Say(Tr("%s zegt ja en komt eraan", "%s said yes and is coming"), from);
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
            ClearOutgoing("verlopen (30 s)");
            Say(Tr("Geen antwoord van %s", "No answer from %s"), to);
        }
        if (s_In.m_Kind != 0 && now >= s_In.m_Until)
            ClearIncoming("verlopen (25 s), banners ingetrokken");
    }

}
