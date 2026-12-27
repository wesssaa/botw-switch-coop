#include "tpa.hpp"

#include "clip_text.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "minigame.hpp"
#include "minigame_menu.hpp"
#include "mouse_input.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "players.hpp"
#include "session.hpp"
#include "transfers.hpp"
#include "warp.hpp"
#include "worlds.hpp"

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
            bool m_Known = false;                     /* de ander stond al in de sessie : is hij weg, dan vervalt de vraag */
        };
        Pending s_In;                                 /* de vraag die in beeld is */
        Pending s_Waiting[coop::players::Max + 2];    /* vragen van anderen : na elkaar */
        Pending s_Out;  /* onze vraag aan de partner */

        /* Aan wie ? (drie of vier spelers) */
        constexpr std::uint64_t PickMs = 12000;
        std::atomic<int> s_PickKind { 0 }, s_PickId { 0 };   /* 0 : er wordt niet gekozen */
        std::uint64_t s_PickUntil = 0;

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

        const char* KindName(int kind) { return kind == Game ? "over een minigame" : kind >= World ? "over de wereld" : kind == Here ? "tpahere" : "tpa"; }

        void Say(const char* format, int peer, int tag = coop::notify::TagNone) {
            char msg[96];
            auto name = coop::net_probe::Name(peer);   /* te lang : de naam korter, nooit wat hij wil */
            coop::ClipText(name.c, sizeof(name.c), name.c, coop::notify::BannerChars - (coop::TextLength(format) - 2));
            std::snprintf(msg, sizeof(msg), format, name.c);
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
            g_OpenFrom.store(0, std::memory_order_relaxed);
            coop::notify::Cancel(coop::notify::TagTpaIn);
        }

        void ClearOutgoing(const char* why) {
            if (s_Out.m_Kind == 0)
                return;
            Logging.Log("[botw-coop] teleport : onze vraag %s aan J%d %s", KindName(s_Out.m_Kind), s_Out.m_From, why);
            s_Out = Pending {};
            coop::notify::Cancel(coop::notify::TagTpaOut);
        }

        void Send(bool request, int peer, int value) {
            if (!g_Outgoing.Push({ request, peer, value }))
                Logging.Log("[botw-coop] teleport : wachtrij vol, bericht aan J%d niet verzonden", peer);
        }

        /* Van het opslaan tot hij weer thuis is teleporteert niemand van of naar een minigame : bij ons niet, en naar hem ook niet. */
        bool RefuseInGame(int peer) {
            if (coop::minigame::Active())
                coop::notify::Post(Tr("Teleporteren kan niet in een minigame", "No teleporting during a minigame"), coop::notify::TagMinigame);
            else if (peer != 0 && coop::minigame::Playing(peer))
                Say(Tr("%s speelt een minigame", "%s is playing a minigame"), peer);
            else
                return false;
            Logging.Log("[botw-coop] teleport : vraag aan J%d kan niet, er loopt een minigame", peer);
            return true;
        }

        /* Een minigame begint of loopt : alles wat nog openstond vervalt, en wie nu iets vraagt krijgt meteen nee. */
        void CloseForGame() {
            const auto travels = [](const Pending& p) { return p.m_Kind == ToPartner || p.m_Kind == Here; };
            if (travels(s_Out)) {
                Send(false, s_Out.m_From, 0);
                ClearOutgoing("ingetrokken : er loopt een minigame");
            }
            if (travels(s_In)) {
                Send(false, s_In.m_From, 0);
                ClearIncoming("geweigerd : er loopt een minigame");
            }
            for (Pending& p : s_Waiting)
                if (travels(p)) {
                    Send(false, p.m_From, 0);
                    Logging.Log("[botw-coop] teleport : vraag van J%d geweigerd, er loopt een minigame", p.m_From);
                    p = Pending {};
                }
        }

        void Ask(int kind, int peer) {
            if (peer == 0) {
                coop::notify::Post(Tr("Teleport: geen partner online", "Teleport: no partner online"), coop::notify::TagNoPartner);
                return;
            }
            if (RefuseInGame(peer))
                return;
            const std::uint64_t now = coop::clock::NowMs();
            if (s_Out.m_Kind != 0 && now < s_Out.m_Until) {
                if (s_Out.m_Kind != kind || s_Out.m_From != peer) {
                    Say(Tr("Wacht op antwoord van %s", "Waiting for %s to answer"), s_Out.m_From);
                    return;
                }
                /* Dezelfde stick nog eens lang : vraag intrekken met TPR 0 van de vrager (een plugin die de vraag kent, laat hem
                   dan vallen ; een oudere negeert het). */
                Send(false, peer, 0);
                ClearOutgoing("ingetrokken");
                Say(Tr("Vraag aan %s ingetrokken", "Request to %s withdrawn"), peer);
                return;
            }
            s_Out = Pending { .m_From = peer, .m_Kind = kind, .m_Until = now + RequestLifeMs };
            Send(true, peer, kind);
            Say(kind == Here ? Tr("Gevraagd aan %s: kom je naar mij?", "Asked %s: will you come to me?")
                    : Tr("Gevraagd aan %s: mag ik naar je toe?", "Asked %s: can I come to you?"), peer, coop::notify::TagTpaOut);
            Logging.Log("[botw-coop] teleport : %s gevraagd aan J%d", KindName(kind), peer);
        }

        void ShowQuestion(std::uint64_t now) {
            s_In.m_ShowAt = now + ShowAgainMs;
            coop::notify::Cancel(coop::notify::TagTpaIn); /* restje van de vorige keer : de knoppen horen als laatste */
            if (s_In.m_Kind >= World)
                coop::notify::Post(WorldText(s_In.m_Kind), coop::notify::TagTpaIn);
            else
            Say(s_In.m_Kind == Here ? Tr("%s vraagt: kom je naar mij?", "%s asks: will you come to me?")
                    : Tr("%s wil naar je toe teleporteren", "%s wants to teleport to you"), s_In.m_From, coop::notify::TagTpaIn);
            /* Nog eens of terug, na een minigame : daar staan de knoppen al in. */
            if (s_In.m_Kind == Game && coop::minigame::Now() == coop::minigame::State::Finished)
                return;
            /* Deze tweede blijft staan (notify.cpp, HoldOpen). */
            char keys[96];
            coop::notify::Post(coop::mouse_input::KeyText(keys, sizeof(keys), coop::notify::BannerChars, coop::mouse::Ask::YesNo) ? keys
                : Tr("Houd ingedrukt: links = ja, rechts = nee", "Hold a stick in: left = yes, right = no"),
                coop::notify::TagTpaIn);
        }

        void Answer(bool yes) {
            if (s_In.m_Kind == Game)
                coop::minigame::Answer(yes);
            else if (s_In.m_Kind >= World)
                coop::worlds::Answer(yes);
            else
                Send(false, s_In.m_From, yes ? 1 : 0);
            ClearIncoming(yes ? "geaccepteerd" : "geweigerd");
        }

        void ShowPick(int id) {
            s_PickId.store(id, std::memory_order_relaxed);
            s_PickUntil = coop::clock::NowMs() + PickMs;
            /* De staande banner toont vanzelf de naam die nu aan de beurt is (notify::UpdateShownText). */
            if (!coop::notify::IsShowing(coop::notify::TagTpaIn)) {
                char text[96];
                coop::notify::Cancel(coop::notify::TagTpaIn);
                if (PickText(text, sizeof(text), false))
                    coop::notify::Post(text, coop::notify::TagTpaIn);
            }
        }

        void ClosePick(const char* why) {
            Logging.Log("[botw-coop] teleport : keuze aan wie klaar, J%d (%s)", s_PickId.load(std::memory_order_relaxed), why);
            s_PickKind.store(0, std::memory_order_release);
            coop::notify::Cancel(coop::notify::TagTpaIn);
        }

        /* Met twee spelers meteen de vraag, anders eerst aan wie. Loopt er al een vraag van ons : die gaat voor (intrekken). */
        void Begin(int kind) {
            const int peer = coop::session::g_Remote.Id();
            if (coop::minigame::Active() && RefuseInGame(0))
                return;
            if (s_Out.m_Kind != 0 && coop::clock::NowMs() < s_Out.m_Until)
                return Ask(kind, s_Out.m_Kind == kind || peer == 0 ? s_Out.m_From : peer);
            if (!coop::players::Many())
                return Ask(kind, peer);
            s_PickKind.store(kind, std::memory_order_release);
            Logging.Log("[botw-coop] teleport : keuze aan wie begonnen (%s)", KindName(kind));
            ShowPick(peer != 0 ? peer : coop::players::g_Table.Next(0));
        }

        /* Vraag van iemand : achteraan, of in de plaats van zijn vorige. */
        void Receive(int from, int kind, std::uint64_t now) {
            const auto same = [&](const Pending& p) { return p.m_Kind != 0 && p.m_From == from && now < p.m_Until; };
            Pending* slot = nullptr;
            for (Pending& p : s_Waiting)
                if (same(p))
                    slot = &p;
            if ((same(s_In) && s_In.m_Kind == kind) || (slot != nullptr && slot->m_Kind == kind)) {
                /* Zelfde vraag nog eens (opnieuw verzonden) : niet nog eens tonen. */
                Logging.Log("[botw-coop] teleport : %s van J%d nog eens ontvangen, al open : genegeerd", KindName(kind), from);
                return;
            }
            for (Pending& p : s_Waiting)
                if (slot == nullptr && p.m_Kind == 0)
                    slot = &p;
            if (slot == nullptr) {
                Send(false, from, 0);
                return;
            }
            if (same(s_In))
                ClearIncoming("vervangen door een nieuwe vraag");
            *slot = Pending { .m_From = from, .m_Kind = kind, .m_Until = now + IncomingLifeMs, .m_Since = now };
            Logging.Log("[botw-coop] teleport : %s ontvangen van J%d, %lu s geldig%s", KindName(kind), from, IncomingLifeMs / 1000,
                s_In.m_Kind != 0 || Picking() ? ", wacht op zijn beurt" : "");
        }

        /* De ander is weggevallen (verbinding weg, of hij verliet de sessie). */
        bool HasLeft(Pending& p) {
            if (p.m_Kind >= World)
                return false;
            const bool online = coop::net_probe::Online(p.m_From);
            p.m_Known |= online;
            return p.m_Known && !online;
        }

    }

    bool HasIncoming() {
        return s_In.m_Kind != 0 && coop::clock::NowMs() < s_In.m_Until;
    }

    const char* WorldText(int kind) {
        if (kind == Game)
            return coop::minigame_menu::Question();
        switch (kind - World) {
            case world_rules::AskJoin: return Tr("Voortgang van deze wereld overnemen?", "Take over this world's progress?");
            case world_rules::AskBring: return Tr("Save van elders: toch meedoen met deze wereld?", "Save from elsewhere: join this world anyway?");
            case world_rules::AskLink: return Tr("Hoort deze save bij deze co-op-wereld?", "Does this save belong to this co-op world?");
            case world_rules::AskHost: return Tr("Verder met de oude co-op-wereld? Nee = nieuw", "Continue the old co-op world? No = new one");
            default: return Tr("Co-op beginnen met deze oude voortgang?", "Start co-op with this old progress?");
        }
    }

    void AskWorld(int status) {
        const auto world = [](const Pending& p) { return p.m_Kind >= World && p.m_Kind < Game; };
        if (world(s_In))
            ClearIncoming("ingetrokken");
        for (Pending& p : s_Waiting)
            if (world(p))
                p = Pending {};
        if (status != 0)
            Receive(0, World + status, coop::clock::NowMs());
    }

    void AskGame(bool open) {
        /* Afzender -1 : zo vervangt hij nooit een vraag van een speler of van de server. */
        if (s_In.m_Kind == Game)
            ClearIncoming("ingetrokken");
        for (Pending& p : s_Waiting)
            if (p.m_Kind == Game)
                p = Pending {};
        if (open)
            Receive(-1, Game, coop::clock::NowMs());
    }

    bool OnHoldLeft(bool invite, int& to) {
        to = 0;
        if (HasIncoming()) {
            const int kind = s_In.m_Kind;
            const int from = s_In.m_From;
            Answer(true);
            if (kind >= World)
                return true;
            if (kind == Here) {
                to = from;
                return false;  /* hij vroeg ons te komen : gewone teleport (rijdend wacht warp.cpp tot we afstappen) */
            }
            Say(Tr("Ja gezegd: %s komt naar je toe", "Said yes: %s is coming to you"), from);
            return true;
        }
        if (!coop::players::Many() && (invite || !coop::config::g_TpConsent || !coop::session::g_Remote.IsActive()))
            return false;
        Begin(ToPartner);
        return true;
    }

    bool AskToGo(int to, bool invite) {
        if (invite || !coop::config::g_TpConsent)
            return false;
        Ask(ToPartner, to);
        return true;
    }

    bool Picking() { return s_PickKind.load(std::memory_order_acquire) != 0; }

    bool PickClick(Side side) {
        const int kind = s_PickKind.load(std::memory_order_relaxed);
        if (kind == 0)
            return false;
        if (side == (kind == Here ? Right : Left))
            ShowPick(coop::players::g_Table.Next(s_PickId.load(std::memory_order_relaxed)));
        else
            ClosePick("gestopt door de speler");
        return true;
    }

    int PickDone(Side side) {
        const int kind = s_PickKind.load(std::memory_order_relaxed), id = s_PickId.load(std::memory_order_relaxed);
        if (kind == 0)
            return 0;
        const bool chosen = side == (kind == Here ? Right : Left) && coop::net_probe::Online(id);
        ClosePick(chosen ? "gekozen" : "gestopt door de speler");
        return chosen ? id : 0;
    }

    bool PickText(char* out, std::size_t cap, bool small) {
        const int kind = s_PickKind.load(std::memory_order_acquire), id = s_PickId.load(std::memory_order_relaxed);
        if (kind == 0 || id == 0)
            return false;
        const auto name = coop::net_probe::ShortName(id, small ? 16 : 13);
        if (small)
            std::snprintf(out, cap, kind == Here ? Tr("Roep %s?", "Call %s?") : Tr("Naar %s?", "To %s?"), name.c);
        else
            std::snprintf(out, cap, kind == Here ? Tr("Roep %s? Klik: volgende, houden: ja", "Call %s? Click: next, hold: yes")
                                                 : Tr("Naar %s? Klik: volgende, houden: ja", "To %s? Click: next, hold: yes"), name.c);
        return true;
    }

    std::uint64_t FilterPad(std::uint64_t buttons) {
        static std::uint64_t s_ReplayUntil = 0;
        static coop::HoldButton s_Stick;
        const std::uint64_t now = coop::clock::NowMs();
        const auto event = s_Stick.Feed((buttons & ButtonStickR) != 0, now);
        NoteHold(Right, event, s_Stick);
        if (event == coop::HoldButton::Event::Released && !s_Stick.Fired() && !PickClick(Right))
            s_ReplayUntil = now + ReplayMs;
        if (event == coop::HoldButton::Event::Fired) {
            if (Picking()) {
                if (const int to = PickDone(Right); to != 0)
                    Ask(Here, to);
            } else if (coop::transfers::AnswerHeld(false)) {
                /* Nee op een aangeboden voorwerp (transfers.cpp). */
            } else if (HasIncoming()) {
                const int from = s_In.m_From;
                const bool world = s_In.m_Kind >= World;
                Answer(false);
                if (!world)
                    Say(Tr("Nee gezegd tegen %s", "Said no to %s"), from);
            } else {
                Begin(Here);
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
        const char* what = Picking() ? Tr("Kiezen", "Choosing") : g_OpenQuestion.load(std::memory_order_relaxed) == 0 && !coop::transfers::OfferAnswerable() ? Tr("Houden", "Holding")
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
        /* Weggevallen : zijn vraag en die van ons aan hem vervallen. Een andere maat van de server verandert niets. */
        if (s_In.m_Kind != 0 && HasLeft(s_In))
            ClearIncoming("vervallen : partner weg");
        for (Pending& p : s_Waiting)
            if (p.m_Kind != 0 && (HasLeft(p) || now >= p.m_Until)) {
                Logging.Log("[botw-coop] teleport : vraag %s van J%d vervallen voor hij in beeld kwam", KindName(p.m_Kind), p.m_From);
                p = Pending {};
            }
        if (s_Out.m_Kind != 0 && HasLeft(s_Out))
            ClearOutgoing("vervallen : partner weg");
        for (Wire w; g_Incoming.Pop(w);) {
            const int from = w.m_Peer;
            if (w.m_Request) {
                Receive(from, w.m_Value, now);
                continue;
            }
            const bool yes = w.m_Value != 0;
            Pending* asked = nullptr;
            for (Pending& p : s_Waiting)
                if (p.m_Kind != 0 && p.m_From == from)
                    asked = &p;
            if (s_Out.m_Kind != 0 && from == s_Out.m_From && now < s_Out.m_Until) {
                const int kind = s_Out.m_Kind;
                Logging.Log("[botw-coop] teleport : antwoord van J%d op %s : %s", from, KindName(kind), yes ? "ja" : "nee");
                ClearOutgoing("beantwoord");
                if (!yes)
                    Say(coop::minigame::Playing(from) ? Tr("%s speelt een minigame", "%s is playing a minigame") : Tr("%s zegt nee", "%s said no"), from);
                else if (kind == ToPartner) {
                    Say(Tr("%s zegt ja: je teleporteert erheen", "%s said yes: teleporting to them"), from);
                    coop::warp::RequestJoin(from);
                } else {
                    Say(Tr("%s zegt ja en komt naar je toe", "%s said yes and is coming to you"), from);
                }
            } else if (s_In.m_Kind != 0 && from == s_In.m_From && !yes) {
                /* TPR 0 van wie ons iets vroeg, zonder open vraag van ons : de vrager trok zijn vraag in. */
                ClearIncoming("ingetrokken door de vrager");
                Say(Tr("%s trok de teleportvraag in", "%s withdrew the teleport request"), from);
            } else if (asked != nullptr && !yes) {
                Logging.Log("[botw-coop] teleport : vraag van J%d ingetrokken voor hij in beeld kwam", from);
                *asked = Pending {};
            } else {
                Logging.Log("[botw-coop] teleport : antwoord van J%d (%s) zonder open vraag : genegeerd", from, yes ? "ja" : "nee");
            }
        }
        if (coop::minigame::Active()) {
            CloseForGame();
            if (Picking())
                ClosePick("er loopt een minigame");
        }
        if (Picking()) {
            const int id = s_PickId.load(std::memory_order_relaxed);
            if (g_Holding.load(std::memory_order_relaxed) != 0)
                s_PickUntil = now + PickMs;
            const int next = coop::net_probe::Online(id) ? id : coop::players::g_Table.Next(0);
            if (next == 0 || now >= s_PickUntil)
                ClosePick(next == 0 ? "niemand meer" : "niets gekozen");
            else if (next != id)
                ShowPick(next);
        }
        /* De oudste die wacht komt aan de beurt. */
        if (s_In.m_Kind == 0 && !Picking()) {
            Pending* first = nullptr;
            for (Pending& p : s_Waiting)
                if (p.m_Kind != 0 && (first == nullptr || p.m_Since < first->m_Since))
                    first = &p;
            if (first != nullptr) {
                s_In = *first;
                *first = Pending {};
                g_OpenFrom.store(s_In.m_From, std::memory_order_relaxed);
                g_OpenQuestion.store(s_In.m_Kind, std::memory_order_release);
                ShowQuestion(now);
            }
        }
        if (s_Out.m_Kind != 0 && now >= s_Out.m_Until) {
            const int to = s_Out.m_From;
            ClearOutgoing("verlopen");
            Say(Tr("Geen antwoord van %s", "No answer from %s"), to);
        }
        if (s_In.m_Kind != 0 && now >= s_In.m_Until)
            ClearIncoming(s_In.m_Seen ? "verlopen zonder antwoord" : "verlopen, banner nooit in beeld geweest");
        if (s_In.m_Kind != 0) {
            if (coop::notify::IsShowing(coop::notify::TagTpaIn)) {
                if (!s_In.m_Seen) {
                    Logging.Log("[botw-coop] teleport : vraag van J%d in beeld na %lu ms", s_In.m_From, now - s_In.m_Since);
                    if (s_In.m_Kind < World)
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
