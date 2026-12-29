#include "partner_ui.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "host_wait.hpp"
#include "key_tips.hpp"
#include "menu_give.hpp"
#include "minigame_menu.hpp"
#include "mouse_input.hpp"
#include "mouse_moves.hpp"
#include "tilt.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "partner_ui_text.hpp"
#include "players.hpp"
#include "pops.hpp"
#include "remote_actor.hpp"
#include "revive.hpp"
#include "seqvalue.hpp"
#include "session.hpp"
#include "status.hpp"
#include "tpa.hpp"
#include "world_rules.hpp"
#include "transfers.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

using coop::config::Tr;

#pragma GCC diagnostic ignored "-Wformat-truncation"

namespace coop::partner_ui {

    namespace {

        /*
         * Adressen in main van BotW 1.9.0, op 2026-12-20 opnieuw gecontroleerd in dumps/main_1.9.0.bin :
         *
         * PauseMenuInfo (scherm 0x2f, ctor 0xe31c54 zet vtable 0x1cf8a30) : update = vfunc +0x300 = 0xe3287c ;
         *   begint met « ldrb w8, [x0, #0xfe] ; sub ; cmp #1 ; b.ls » (alleen in toestand 1 en 2). Zijn layout staat op
         *   this+0x30 : het spel zet daar zelf de rupees mee (0xe33ddc : setText([this+0x30], "T_Rupee_00", ...)).
         * De minimap is het kaartscherm zelf, in een kleine stand (0 = minimap, 1 = grote kaart) :
         *   - AppMap (scherm 0x2a, ctor 0xdf6c40 zet vtable 0x1ce8298) : update = vfunc +0x300 = 0xdf7f9c ; stand =
         *     [[main+0x1e17ef8]+0x848] (0xd7a964), gezet door 0xdf7da0, die meteen ook de animatie « MiniMap » omzet ;
         *   - AppMapDungeon (scherm 0x22, ctor 0xdee820 zet vtable 0x1ce7c18 ; Titanen, kasteel van Hyrule en de laatste
         *     proef : 0xdf40c0) : update = vfunc +0x300 = 0xdf0ab0 ; stand = [[main+0x1e17020]+0xd78] (0xd74db0), gezet
         *     door 0xdf50c4.
         *   Hun layout staat op this+0x30. De klok (PaTime_00) is geen goede plek : die toont het spel pas na
         *   FindDungeon_Activated (0xe80a60 : TimeMgr+0x14e), de minimap al eerder.
         * MainScreen3D (scherm 2, ctor 0xe18808 zet vtable 0x1cf3b28 ; NIET 0x1cf4120, dat is scherm 0x24) :
         *   update = vfunc +0x300 = 0xe1a5e8, die 0xe1bdd4 (levensbalken van vijanden) aanroept (0xe1aa4c, 0xe1ab48).
         *   - 0xe18e5c(this, Req*) : aanvraag ; neemt zelf het slot this+0x3628 ; niets als (u16 [this+0x2aa] & 2) == 0
         *     (HUD verborgen) of als het punt achter de camera ligt ; houdt de 10 dichtste (vakken [this+0x3670][i]).
         *     Zo vraagt ook het spel het aan (0xe7ac60, aangeroepen door de vijanden : 0x57f718).
         *   - 0xe1bdd4 : verwerkt de vakken, en kopieert vak i daarna naar de lijst this+0x36c0 + i*0x1c (id op +0x14),
         *     met positie 0 ; de balk van vak i is [this+0x3680][i] (aantal op +0x3678), zijn animatie « Number »
         *     [this+0x36a8][i] (aantal op +0x36a0). Zichtbaar als Req.show, als de balk niet vol is, of als het spel
         *     het doel « kent ».
         *   - PaEnemyGauge_00 : T_HP_00 / T_HPColon_00 / T_HPFull_00 hebben GEEN tekst-ID ('-') : het spel schrijft er
         *     nooit echt in (setText "T_HP_00" vindt niets). Hun zichtbaarheid komt van de animatie « Number »
         *     (FLVI : beeld 0 verborgen, beeld 1 zichtbaar) ; wij zetten de tekst zelf (TextBox::SetString) en
         *     stoppen de animatie op het laatste beeld (vfunc +0xd8), zoals het spel doet voor een « bekend » doel.
         * setText 0xe849a0(layout, SafeString* id, SafeString* utf8) : zet de tekst (UTF-8 -> UTF-16, max. 128 tekens)
         *   op elk tekstvak met tekst-ID '@' + id onder [layout+0x18] (niet in parts) ; geeft het aantal terug.
         * SafeString : vtable = [main+0x1d66260] + 0x10 (zo laadt het spel hem, bv. 0xe21f10).
         * Tekstvak (TextBox van het spel) : vtable 0x1d0e878 ; +0x60 FindPaneByName (0x274f0, naam op pane+0xb8),
         *   +0x100 SetString(const char16_t*, u16) (0xf673d4).
         * Animatie (nn::ui2d animator van het spel) : vtable 0x1d0eea0 ; +0xd8 = stoppen op het laatste beeld (0xf6c8c4).
         */
        constexpr std::uintptr_t PauseInfoUpdate = 0xe3287c;
        constexpr std::uintptr_t PauseInfoVtable = 0x1cf8a30;
        constexpr std::uintptr_t MapUpdate = 0xdf7f9c;
        constexpr std::uintptr_t DungeonMapUpdate = 0xdf0ab0;
        constexpr std::uintptr_t GaugeUpdate = 0xe1bdd4;
        constexpr std::uintptr_t MainScreen3DVtable = 0x1cf3b28;
        constexpr std::uintptr_t RequestGauge = 0xe18e5c;
        constexpr std::uintptr_t SetTextById = 0xe849a0;
        constexpr std::uintptr_t SafeStringVtableGot = 0x1d66260;
        constexpr std::uintptr_t TextBoxVtable = 0x1d0e878;
        constexpr std::uintptr_t AnimatorVtable = 0x1d0eea0;

        /* Tekst-ID's (zonder '@') en namen van de tekstvakken uit tools/build_coop_layout.py. */
        constexpr const char* PauseTextId = "T_CoopP_00";
        constexpr const char* MinimapTextId = "T_CDst_00";

        /* Eigen vast id voor de levensbalk (de vijanden gebruiken hun actor+0x60 ; 0xffffffff = leeg vak). */
        constexpr std::uint32_t GaugeId = 0x434f4f50; /* "COOP" */
        constexpr int GaugeSlots = 10;
        constexpr float GaugeHeightM = 2.2f;
        constexpr float GaugeRangeM = 35.0f;
        constexpr std::uint64_t PuppetMaxAgeMs = 500;
        constexpr std::uint64_t LifeMaxAgeMs = 4000;
        constexpr std::uint64_t PoseMaxAgeMs = 5000;
        constexpr std::uint64_t PartMs = 3000;   /* onder de minimap : zo lang per onderdeel */

        struct SafeString {
            std::uintptr_t m_Vtable;
            const char* m_Str;
        };

        /* Aanvraag van een levensbalk (0x1c bytes, gelezen in 0xe18e5c). */
        struct GaugeRequest {
            float m_Pos[3];
            std::uint32_t m_Life;
            std::uint32_t m_MaxLife;
            std::uint32_t m_Id;
            std::uint8_t m_Show;      /* +0x18 : balk tonen, ook vol */
            std::uint8_t m_Unk19;     /* +0x19 : 1 bij de herhaalde aanvragen van het spel */
            std::uint8_t m_Unk1a;     /* +0x1a */
            std::uint8_t m_HardMode;  /* +0x1b : kleur van Master Mode */
        };
        static_assert(sizeof(GaugeRequest) == 0x1c);

        using SetTextFn = int (*)(std::uintptr_t layout, const SafeString* id, const SafeString* text);
        using RequestFn = void (*)(std::uintptr_t screen, const GaugeRequest* request);
        using FindPaneFn = std::uintptr_t (*)(std::uintptr_t pane, const char* name, bool recursive);
        using SetStringFn = void (*)(std::uintptr_t textBox, const char16_t* text, std::uint16_t dstIdx);
        using AnimatorFn = void (*)(std::uintptr_t animator);

        std::uintptr_t Base() {
            return exl::util::GetMainModuleInfo().m_Total.m_Start;
        }

        bool Plausible(std::uintptr_t p) {
            return p >= 0x10000 && (p & 7) == 0 && p < (1ull << 48);
        }

        template <typename T>
        T Read(std::uintptr_t address) {
            return *reinterpret_cast<const T*>(address);
        }

        bool Enabled() {
            return coop::config::g_PartnerHudInGame.load(std::memory_order_relaxed);
        }

        /* Object met de verwachte vtable ; anders een logregel (eenmaal per soort) en false. */
        bool HasVtable(std::uintptr_t object, std::uintptr_t vtable, const char* what, bool& warned) {
            if (!Plausible(object))
                return false;
            const auto found = Read<std::uintptr_t>(object);
            if (found == Base() + vtable)
                return true;
            if (!warned) {
                warned = true;
                Logging.Log("[botw-coop] partner in het spel : onverwachte vtable 0x%lx bij %s (verwacht main+0x%lx) : niets gedaan",
                    found, what, vtable);
            }
            return false;
        }

        /* Tekst op de tekstvakken met tekst-ID '@' + id van deze layout ; aantal gevonden tekstvakken, -1 als onmogelijk. */
        int SetText(std::uintptr_t layout, const char* id, const char* utf8) {
            const auto got = Read<std::uintptr_t>(Base() + SafeStringVtableGot);
            if (!Plausible(layout) || got == 0)
                return -1;
            const SafeString idString { got + 0x10, id };
            const SafeString text { got + 0x10, utf8 };
            return reinterpret_cast<SetTextFn>(Base() + SetTextById)(layout, &idString, &text);
        }

        /* Een tekstvak met deze tekst-ID in deze layout : bijhouden welke layout het niet heeft (dan niets meer doen
           tot er een andere layout is) en eenmaal loggen of het gevonden is. */
        struct TextTarget {
            const char* m_What;       /* voor de log */
            const char* m_Pane;
            const char* m_Id;
            std::uintptr_t m_Layout = 0;
            bool m_Missing = false;
            bool m_Found = false;
            char m_Shown[128] = {};
            int m_SinceSet = 0;

            /* Elke keer opnieuw gezocht (setText van het spel loopt de panes af) ; bij gelijke tekst om de 60 keer. */
            void Show(std::uintptr_t layout, const char* text) {
                bool force = false;
                if (layout != m_Layout) {
                    m_Layout = layout;
                    m_Missing = false;
                    m_Found = false;
                    force = true;
                }
                if (m_Missing)
                    return;
                if (!force && std::strcmp(text, m_Shown) == 0 && ++m_SinceSet < 60)
                    return;
                const int count = SetText(layout, m_Id, text);
                m_SinceSet = 0;
                if (count <= 0) {
                    m_Missing = true;
                    Logging.Log("[botw-coop] partner in het spel : tekstvak %s (@%s) niet gevonden in %s (layout 0x%lx, code %d) : "
                        "Pack/Bootup.pack van de mod ontbreekt of is oud ; niets getoond", m_Pane, m_Id, m_What, layout, count);
                    return;
                }
                if (!m_Found) {
                    m_Found = true;
                    Logging.Log("[botw-coop] partner in het spel : tekstvak %s gevonden in %s (layout 0x%lx)", m_Pane, m_What, layout);
                }
                if (std::strcmp(text, m_Shown) != 0) {
                    static std::uint64_t s_TextLogAt = 0;
                    if (const auto t = coop::clock::NowMs(); t - s_TextLogAt >= 10000) {
                        s_TextLogAt = t;
                        Logging.Log("[botw-coop] partner in het spel : %s toont \"%s\"", m_What, text);
                    }
                    std::snprintf(m_Shown, sizeof(m_Shown), "%s", text);
                }
            }
        };

        TextTarget s_PauseText { "het pauzemenu", "T_CoopPartner_00", PauseTextId };

        /* ---- Pauzemenu : naam en online/offline ---- */

        char s_LastName[44] = {};
        bool s_EverPartner = false;

        /* 0 : wij kunnen nog niet redden ; 1 : de partner kan ons nog niet redden ; leeg als de klok niet loopt. */
        void RescueClocks(char (&out)[2][24]) {
            if (!coop::config::g_Revive)
                return;
            coop::partner_ui_text::RescueClock(coop::revive::OwnLeft(), true, coop::config::g_English, out[0], sizeof(out[0]));
            coop::partner_ui_text::RescueClock(coop::revive::PartnerLeft(), false, coop::config::g_English, out[1], sizeof(out[1]));
        }

        constexpr int PauseChars = 64;   /* zoveel houdt het tekstvak */

        void PauseText(char (&out)[128]) {
            if (coop::tpa::HoldText(out, sizeof(out)) || coop::tpa::PickText(out, sizeof(out), false))
                return;
            const int peer = coop::session::g_Remote.Id();
            if (peer != 0) {
                const auto name = coop::net_probe::Name(peer);
                std::snprintf(s_LastName, sizeof(s_LastName), "%s", name.c);
                s_EverPartner = true;
            }
            if (const int question = coop::tpa::g_OpenQuestion.load(std::memory_order_relaxed); question == coop::tpa::Game) {
                char asks[64];
                std::snprintf(asks, sizeof(asks), "%s?", coop::minigame_menu::QuestionGame());
                if (coop::mouse_input::KeyQuestion(out, sizeof(out), PauseChars, asks, coop::mouse::Ask::Tail))
                    return;
                std::snprintf(out, sizeof(out), Tr("%s? \xc2\xb7 Linkerstick in: ja \xc2\xb7 rechter: nee", "%s? \xc2\xb7 Press left stick: yes \xc2\xb7 right: no"), coop::minigame_menu::QuestionGame());
                return;
            } else if (question >= coop::tpa::World) {
                const bool old = question == int { coop::tpa::World } + int { coop::world_rules::AskHost };
                if (coop::mouse_input::KeyQuestion(out, sizeof(out), PauseChars, old ? Tr("Oude co-op-wereld?", "Old co-op world?") : Tr("Save delen?", "Share save?"),
                        old ? coop::mouse::Ask::OldWorld : coop::mouse::Ask::Tail))
                    return;
                std::snprintf(out, sizeof(out), "%s", old
                        ? Tr("Oude co-op-wereld? \xc2\xb7 Linkerstick in: ja \xc2\xb7 rechter: nieuw", "Old co-op world? \xc2\xb7 Press left stick: yes \xc2\xb7 right: new")
                        : Tr("Save delen? \xc2\xb7 Linkerstick in: ja \xc2\xb7 rechter: nee", "Share save? \xc2\xb7 Press left stick: yes \xc2\xb7 right: no"));
                return;
            }
            if (coop::minigame_menu::HelpText(out, sizeof(out)))
                return;
            if (!s_EverPartner) {
                out[0] = '\0';
                return;
            }
            if (const int question = coop::tpa::g_OpenQuestion.load(std::memory_order_relaxed); question != 0) {
                char asks[96];
                std::snprintf(asks, sizeof(asks), question == coop::tpa::Here ? Tr("%s roept jou", "%s calls you") : Tr("%s wil komen", "%s wants in"),
                    coop::net_probe::ShortName(coop::tpa::g_OpenFrom.load(std::memory_order_relaxed), 20).c);
                if (coop::mouse_input::KeyQuestion(out, sizeof(out), PauseChars, asks, coop::mouse::Ask::Tail))
                    return;
                std::snprintf(out, sizeof(out), question == coop::tpa::Here
                        ? Tr("%s roept jou \xc2\xb7 Linkerstick in: ja \xc2\xb7 rechter: nee", "%s calls you \xc2\xb7 Press left stick: yes \xc2\xb7 right: no")
                        : Tr("%s wil komen \xc2\xb7 Linkerstick in: ja \xc2\xb7 rechter: nee", "%s wants in \xc2\xb7 Press left stick: yes \xc2\xb7 right: no"),
                    coop::net_probe::ShortName(coop::tpa::g_OpenFrom.load(std::memory_order_relaxed), 20).c);
                return;
            }
            if (coop::host_wait::Waiting()) {
                coop::host_wait::Text(out, sizeof(out));
                return;
            }
            /* Geven vanuit het menu : vraag, uitslag of uitleg. */
            if (coop::menu_give::HelpText(out, sizeof(out)) || coop::transfers::MenuText(out, sizeof(out)))
                return;
            /* "·" = U+00B7 (in de lettertypen Normal_00 en NormalS_00 van het spel). */
            int len = 0;
            if (coop::players::Many()) {
                coop::players::Info info;
                for (int i = 0; i < coop::players::Max; i++)
                    if (coop::players::g_Table.At(i, info)) {
                        /* Drie namen passen zo in het tekstvak. */
                        len += std::snprintf(out + len, sizeof(out) - len, "%s \xc2\xb7 ", coop::net_probe::ShortName(info.m_Id, 16).c);
                    }
                len += std::snprintf(out + len, sizeof(out) - len, "online");
            } else
                len = std::snprintf(out, sizeof(out), "%s \xc2\xb7 %s", s_LastName, peer != 0 ? "online" : "offline");
            /* Lopende klokken van het redden erachter, zolang ze in het tekstvak passen (64 tekens). */
            char clocks[2][24] = {};
            RescueClocks(clocks);
            for (const auto& clock : clocks) {
                const int more = static_cast<int>(std::strlen(clock)) + 4;
                if (clock[0] != '\0' && len + more <= 64)
                    len += std::snprintf(out + len, sizeof(out) - len, " \xc2\xb7 %s", clock);
            }
        }

        bool s_PauseWarned = false;

        void OnPauseMenuInfo(std::uintptr_t self) {
            if (!HasVtable(self, PauseInfoVtable, "PauseMenuInfo::update", s_PauseWarned))
                return;
            const auto state = Read<std::uint8_t>(self + 0xfe);
            if (state != 1 && state != 2)
                return;
            coop::key_tips::FooterFrame(Read<std::uintptr_t>(self + 0x30));
            if (!Enabled())
                return;
            const auto layout = Read<std::uintptr_t>(self + 0x30);
            if (!Plausible(layout))
                return;
            char text[128];
            PauseText(text);
            s_PauseText.Show(layout, text);
        }

        /* ---- Minimap : alleen vragen en lopende klokken ; hoe ver de ander is staat er sinds V1.1 niet meer ---- */

        /* Onder de minimap is plaats voor een regel : lopende klokken wisselen elkaar rustig af. */
        void MinimapText(char (&out)[128]) {
            if (coop::host_wait::Waiting()) {
                coop::host_wait::Text(out, sizeof(out), true);
                return;
            }
            if (coop::tpa::HoldText(out, sizeof(out)) || coop::tpa::PickText(out, sizeof(out), true))
                return;
            if (coop::tpa::g_OpenQuestion.load(std::memory_order_relaxed) != 0) {
                if (!coop::mouse_input::KeyText(out, sizeof(out), 24, coop::mouse::Ask::OnlyYes))
                    std::snprintf(out, sizeof(out), "%s", Tr("Linkerstick in = ja", "Press left stick = yes"));
                return;
            }
            if (coop::mouse_moves::BowText(out, sizeof(out)) || coop::tilt::HintText(out, sizeof(out)))
                return;
            char parts[2][128] = {};
            char clocks[2][24] = {};
            int n = 0;
            RescueClocks(clocks);
            for (const auto& clock : clocks)
                if (clock[0] != '\0')
                    std::snprintf(parts[n++], sizeof(parts[0]), "%s", clock);
            std::snprintf(out, sizeof(out), "%s", n == 0 ? "" : parts[coop::clock::NowMs() / PartMs % n]);
        }

        /* Kaartscherm dat ook de minimap is ; de tekst staat in zijn eigen layout en is dus net zo zichtbaar. */
        struct MapScreen {
            std::uintptr_t m_Vtable;
            std::uintptr_t m_Manager;   /* main+... : wijzer naar het object met de stand */
            std::uintptr_t m_Mode;      /* int in dat object : 0 = minimap, 1 = grote kaart */
            TextTarget m_Text;
            bool m_Warned = false;
        };

        MapScreen s_Map { 0x1ce8298, 0x1e17ef8, 0x848, { "de minimap", "T_CoopDist_00", MinimapTextId } };
        MapScreen s_DungeonMap { 0x1ce7c18, 0x1e17020, 0xd78, { "de minimap (Titaan/kasteel)", "T_CoopDist_00", MinimapTextId } };

        void OnMap(std::uintptr_t self, MapScreen& map) {
            if (!Enabled() && map.m_Text.m_Shown[0] == '\0')
                return;
            if (!HasVtable(self, map.m_Vtable, map.m_Text.m_What, map.m_Warned))
                return;
            const auto layout = Read<std::uintptr_t>(self + 0x30);
            if (!Plausible(layout))
                return;
            char text[128] = {};  /* leeg op de grote kaart */
            const auto manager = Read<std::uintptr_t>(Base() + map.m_Manager);
            if (Enabled() && Plausible(manager) && Read<std::int32_t>(manager + map.m_Mode) == 0)
                MinimapText(text);
            map.m_Text.Show(layout, text);
        }

        /* ---- Levensbalk boven elke pop : vak 0 is de maat, daarna de extra poppen (pops.hpp) ---- */

        struct PuppetSample {
            std::uint64_t m_TimeMs = 0;
            float m_Pos[3] = {};
            int m_Id = 0;            /* extra pop : van wie */
            bool m_Valid = false;
        };
        constexpr int Pops = 1 + coop::pops::Extra;
        coop::SeqValue<PuppetSample> s_Puppet[Pops];

        bool s_GaugeWarned = false;
        struct Gauge {
            bool m_Requested = false;
            int m_Peer = 0;
            int m_Life = -1, m_Max = -1;
            float m_Distance = 0.0f;
            std::uint64_t m_LogAt = 0;
            int m_Slot = -2;
            GaugeRequest m_Last {};
            std::uint64_t m_LastMs = 0;
            char16_t m_Name[coop::partner_ui_text::NameChars + 1] = {};
            int m_Number = 0;        /* zijn spelernummer, naast de balk in zijn kleur (T_CoopNr1_00 .. 4) */
            int m_NameAge = 0;
        };
        Gauge s_Gauges[Pops];
        int s_GaugeLogs = 0;

        bool PartnerLife(int& life, int& maxLife) {
            const int peer = coop::session::g_Remote.Id();
            if (peer == 0 || coop::status::g_RemoteLifeFrom.load() != peer
                || coop::clock::NowMs() - coop::status::g_RemoteLifeAt.load() >= LifeMaxAgeMs)
                return false;
            life = coop::status::g_RemoteLife.load();
            maxLife = coop::status::g_RemoteMax.load();
            return life >= 0 && maxLife > 0 && maxLife <= 1000;
        }

        bool PopLife(int id, int& life, int& maxLife) {
            coop::players::Life last;
            for (int i = 0; id != 0 && i < coop::players::Max; i++)
                if (coop::players::g_Table.LifeAt(i, coop::clock::NowMs(), last) && last.m_Id == id) {
                    life = last.m_Life;
                    maxLife = last.m_Max;
                    return life >= 0 && maxLife > 0 && maxLife <= 1000;
                }
            return false;
        }

        /* Laatste goede aanvraag : mislukt een lezing een enkel beeld (gelijktijdig schrijven, haperend beeld), dan die
           nog even herhalen in plaats van de balk een beeld weg te laten (gebruiker 21-12-2026 : "flikkeren van de
           health bar boven iemands hoofd"). */
        constexpr std::uint64_t GaugeHoldMs = 400;

        void RepeatLastGauge(std::uintptr_t self, Gauge& gauge) {
            if (gauge.m_LastMs == 0 || coop::clock::NowMs() - gauge.m_LastMs > GaugeHoldMs)
                return;
            reinterpret_cast<RequestFn>(Base() + RequestGauge)(self, &gauge.m_Last);
            gauge.m_Requested = true;
        }

        void RequestPartnerGauge(std::uintptr_t self, int pop) {
            Gauge& gauge = s_Gauges[pop];
            gauge.m_Requested = false;
            if (coop::cutscene::IsEventActive() || !coop::game::IsWorldReady()) {
                gauge.m_LastMs = 0;
                return;
            }
            PuppetSample puppet;
            if (!s_Puppet[pop].TryLoad(puppet) || !puppet.m_Valid || coop::clock::NowMs() - puppet.m_TimeMs > PuppetMaxAgeMs)
                return RepeatLastGauge(self, gauge);
            int life = -1, maxLife = -1;
            coop::game::PlayerState player;
            const int peer = pop == 0 ? coop::session::g_Remote.Id() : puppet.m_Id;
            if (!(pop == 0 ? PartnerLife(life, maxLife) : PopLife(peer, life, maxLife)) || !coop::game::ReadPlayer(player))
                return RepeatLastGauge(self, gauge);
            const float dx = puppet.m_Pos[0] - player.m_Pos[0];
            const float dy = puppet.m_Pos[1] - player.m_Pos[1];
            const float dz = puppet.m_Pos[2] - player.m_Pos[2];
            const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (!std::isfinite(distance) || distance > GaugeRangeM) {
                gauge.m_LastMs = 0;
                return;
            }
            GaugeRequest request {};
            request.m_Pos[0] = puppet.m_Pos[0];
            request.m_Pos[1] = puppet.m_Pos[1] + GaugeHeightM;
            request.m_Pos[2] = puppet.m_Pos[2];
            request.m_Life = static_cast<std::uint32_t>(life > maxLife ? maxLife : life);
            request.m_MaxLife = static_cast<std::uint32_t>(maxLife);
            request.m_Id = GaugeId + pop;
            request.m_Show = 1;
            request.m_Unk19 = 1;
            reinterpret_cast<RequestFn>(Base() + RequestGauge)(self, &request);
            gauge.m_Requested = true;
            gauge.m_Peer = peer;
            gauge.m_Last = request;
            gauge.m_LastMs = coop::clock::NowMs();
            gauge.m_Life = life;
            gauge.m_Max = maxLife;
            gauge.m_Distance = distance;
        }

        /* Tekstvak van de balk : opnieuw gezocht, alleen geschreven als het echt een tekstvak van het spel is. */
        bool SetPaneText(std::uintptr_t root, const char* pane, const char16_t* text) {
            const auto rootVtable = Read<std::uintptr_t>(root);
            if (!Plausible(rootVtable))
                return false;
            const auto box = reinterpret_cast<FindPaneFn>(Read<std::uintptr_t>(rootVtable + 0x60))(root, pane, true);
            if (!Plausible(box) || Read<std::uintptr_t>(box) != Base() + TextBoxVtable)
                return false;
            reinterpret_cast<SetStringFn>(Read<std::uintptr_t>(Base() + TextBoxVtable + 0x100))(box, text, 0);
            return true;
        }

        bool SetGaugeText(std::uintptr_t root, const char* pane, int quarters) {
            char16_t text[8];
            coop::partner_ui_text::Hearts(quarters, text, 5);  /* buffer van het tekstvak : 10 bytes */
            return SetPaneText(root, pane, text);
        }

        std::uintptr_t GaugeRoot(std::uintptr_t self, int slot) {
            const auto wrappers = Read<std::int32_t>(self + 0x3678) > slot ? Read<std::uintptr_t>(self + 0x3680) : 0;
            const auto wrapper = Plausible(wrappers) ? Read<std::uintptr_t>(wrappers + 8 * slot) : 0;
            const auto root = Plausible(wrapper) ? Read<std::uintptr_t>(wrapper + 0x18) : 0;
            return Plausible(root) ? root : 0;
        }

        /* ---- Naam boven de levensbalk (T_CoopName_00, in dezelfde layout als de balk) ----
           De naam hangt aan de balk en verdwijnt dus samen met de balk. Een leeg vak houdt hem zolang de balk uitvliegt ;
           krijgt een vijand het vak, dan gaat de tekst eruit voordat het beeld getekend wordt. */
        std::uintptr_t s_NameRoots[GaugeSlots] = {}; /* vakken waar de naam in staat */
        int s_NamePops[GaugeSlots] = {};             /* van welke pop */
        std::uintptr_t s_NameMissing = 0;            /* scherm zonder dit tekstvak */

        /* Welke pop bij het id van een balk hoort ; -1 : geen. */
        int PopOf(std::uint32_t id) { return id - GaugeId < static_cast<std::uint32_t>(Pops) ? static_cast<int>(id - GaugeId) : -1; }

        bool AnyName() {
            for (const auto root : s_NameRoots)
                if (root != 0)
                    return true;
            return false;
        }

        /* Een vak per nummer, elk met zijn eigen kleur in de layout. number 0 : alles leeg. */
        void SetNumber(std::uintptr_t root, int number) {
            for (int n = 1; n <= 4; n++) {
                char pane[24];
                std::snprintf(pane, sizeof(pane), "T_CoopNr%d_00", n);
                const char16_t text[3] = { u'P', static_cast<char16_t>(u'0' + n), 0 };
                if (!SetPaneText(root, pane, n == number ? text : u""))
                    return;
            }
        }

        void UpdateNames(std::uintptr_t self) {
            constexpr const char* Pane = "T_CoopName_00";
            for (int i = 0; i < GaugeSlots; i++) {
                const auto id = Read<std::uint32_t>(self + 0x36d4 + 0x1c * i);
                const auto root = GaugeRoot(self, i);
                const int pop = PopOf(id);
                if (s_NameRoots[i] != 0 && pop != s_NamePops[i] && (id != 0xffffffff || root != s_NameRoots[i])) {
                    if (root == s_NameRoots[i]) {
                        SetPaneText(root, Pane, u"");
                        SetNumber(root, 0);
                    }
                    s_NameRoots[i] = 0;
                }
                if (pop < 0 || root == 0 || self == s_NameMissing)
                    continue;
                Gauge& gauge = s_Gauges[pop];
                /* Zelden werk : de naam vier keer per seconde nalezen, en alleen schrijven als er iets nieuws is (of om de 2 s). */
                bool write = root != s_NameRoots[i];
                if (const int peer = pop == 0 ? coop::session::g_Remote.Id() : gauge.m_Peer; peer != 0 && (write || gauge.m_NameAge % 8 == 0)) {
                    char16_t name[coop::partner_ui_text::NameChars + 1] = {};
                    const int number = coop::players::g_Table.NumberOf(peer);
                    write |= number != gauge.m_Number;
                    gauge.m_Number = number;
                    if (coop::partner_ui_text::PartnerName(coop::net_probe::PlainName(peer).c, name) == 0) {
                        char fallback[24];
                        std::snprintf(fallback, sizeof(fallback), Tr("Speler %d", "Player %d"), number > 0 ? number : peer);
                        coop::partner_ui_text::PartnerName(fallback, name);
                    }
                    if (std::memcmp(name, gauge.m_Name, sizeof(gauge.m_Name)) != 0) {
                        std::memcpy(gauge.m_Name, name, sizeof(gauge.m_Name));
                        write = true;
                    }
                }
                if (!write && ++gauge.m_NameAge < 60)
                    continue;
                gauge.m_NameAge = 1;
                if (!SetPaneText(root, Pane, gauge.m_Name)) {
                    s_NameMissing = self;
                    s_NameRoots[i] = 0;
                    Logging.Log("[botw-coop] partner in het spel : tekstvak %s niet gevonden : Pack/Bootup.pack van de mod is oud ; geen naam boven de partner", Pane);
                    continue;
                }
                SetNumber(root, gauge.m_Number);
                static bool s_Said = false;
                if (!s_Said) {
                    s_Said = true;
                    Logging.Log("[botw-coop] partner in het spel : naam boven de levensbalk van de partner gezet (vak %d)", i);
                }
                s_NameRoots[i] = root;
                s_NamePops[i] = pop;
            }
        }

        /* ---- Onderaan links : wie er meespelen ("P1: naam"), elk in zijn kleur (T_CoopPl1_00 .. 4) ----
           In het scherm van de levensbalken en de uithoudingsmeter, dus weg als het spel zijn HUD verbergt. */
        char16_t s_List[4][coop::partner_ui_text::ListChars + 1] = {};
        std::uintptr_t s_ListRoot = 0, s_ListMissing = 0;
        int s_ListAge = 0;
        bool s_ListOn = false;
        std::atomic<std::uint64_t> s_ListAtMs { 0 };   /* laatste keer dat het scherm zelf bijgewerkt werd */

        void ListLine(int number, char16_t (&out)[coop::partner_ui_text::ListChars + 1]) {
            int id = 0;
            if (number == coop::players::g_Table.Own())
                id = coop::session::g_LocalId.load();
            coop::players::Info info;
            for (int i = 0; id == 0 && i < coop::players::Max; i++)
                if (coop::players::g_Table.At(i, info) && info.m_Number == number)
                    id = info.m_Id;
            if (id != 0)
                coop::partner_ui_text::ListName(coop::net_probe::PlainName(id).c, number, coop::config::g_English, out);
        }

        /* Tijdens een gesprek of filmpje werkt het spel dit scherm niet meer bij, maar het blijft wel getekend : dan zelf legen.
           Zodra het scherm weer loopt zet UpdateList de namen terug. Fil du jeu. */
        void ClearFrozenList() {
            if (!s_ListOn || !coop::cutscene::IsEventActive() || !coop::game::IsWorldReady()
                || coop::clock::NowMs() - s_ListAtMs.load(std::memory_order_relaxed) < 150
                || !coop::game::CanReadMemory(s_ListRoot, 0x40))
                return;
            s_ListOn = false;
            for (int n = 1; n <= 4; n++) {
                char pane[24];
                std::snprintf(pane, sizeof(pane), "T_CoopPl%d_00", n);
                if (s_List[n - 1][0] != 0 && !SetPaneText(s_ListRoot, pane, u""))
                    return;
                std::memset(s_List[n - 1], 0, sizeof(s_List[n - 1]));
            }
            static int s_Logs = 0;
            if (s_Logs++ < 10)
                Logging.Log("[botw-coop] spelerslijst : weg tijdens een gesprek of filmpje");
        }

        void UpdateList(std::uintptr_t self) {
            s_ListAtMs.store(coop::clock::NowMs(), std::memory_order_relaxed);
            const bool hud = (Read<std::uint16_t>(self + 0x2aa) & 2) != 0;
            const bool on = Enabled() && hud && coop::players::g_Table.Own() != 0 && coop::game::IsWorldReady() && !coop::cutscene::IsEventActive();
            const auto layout = Read<std::uintptr_t>(self + 0x30);
            const auto root = Plausible(layout) ? Read<std::uintptr_t>(layout + 0x18) : 0;
            if (!Plausible(root) || root == s_ListMissing)
                return;
            const bool fresh = root != s_ListRoot;
            if (!fresh && on == s_ListOn && (!on || ++s_ListAge % 30 != 0))
                return;
            const bool again = fresh || s_ListAge >= 300;   /* om de 10 s alles opnieuw */
            if (again)
                s_ListAge = 0;
            s_ListRoot = root;
            s_ListOn = on;
            for (int n = 1; n <= 4; n++) {
                char16_t line[coop::partner_ui_text::ListChars + 1] = {};
                if (on)
                    ListLine(n, line);
                if (!again && std::memcmp(line, s_List[n - 1], sizeof(line)) == 0)
                    continue;
                char pane[24];
                std::snprintf(pane, sizeof(pane), "T_CoopPl%d_00", n);
                if (!SetPaneText(root, pane, line)) {
                    s_ListMissing = root;
                    Logging.Log("[botw-coop] spelerslijst : tekstvak %s niet gevonden (scherm main+0x%lx) : Pack/Bootup.pack van de mod is oud", pane, MainScreen3DVtable);
                    return;
                }
                if (std::memcmp(line, s_List[n - 1], sizeof(line)) != 0) {
                    std::memcpy(s_List[n - 1], line, sizeof(line));
                    static int s_Logs = 0;
                    if (s_Logs++ < 40)
                        Logging.Log("[botw-coop] spelerslijst : P%d %s", n, line[0] != 0 ? "staat onderin" : hud ? "weg" : "weg (HUD verborgen)");
                }
            }
        }

        /* ---- Uitslag van een minigame, midden in beeld (T_CoopMg0_00 .. 5), in hetzelfde scherm ---- */
        char16_t s_Result[coop::minigame_menu::HudLines][coop::minigame_menu::HudChars + 1] = {};
        std::uintptr_t s_ResultRoot = 0, s_ResultMissing = 0;
        bool s_ResultOn = false;

        void UpdateResult(std::uintptr_t self) {
            const bool on = coop::minigame_menu::HudOn() && !coop::cutscene::IsEventActive();
            if (!on && !s_ResultOn)
                return;
            const auto layout = Read<std::uintptr_t>(self + 0x30);
            const auto root = Plausible(layout) ? Read<std::uintptr_t>(layout + 0x18) : 0;
            if (!Plausible(root) || root == s_ResultMissing || (on && (Read<std::uint16_t>(self + 0x2aa) & 2) == 0))
                return;
            const bool fresh = root != s_ResultRoot;
            s_ResultRoot = root;
            s_ResultOn = on;
            for (int n = 0; n < coop::minigame_menu::HudLines; n++) {
                char16_t line[coop::minigame_menu::HudChars + 1] = {};
                if (on)
                    coop::minigame_menu::HudLine(n, line);
                if (!fresh && std::memcmp(line, s_Result[n], sizeof(line)) == 0)
                    continue;
                char pane[24];
                std::snprintf(pane, sizeof(pane), "T_CoopMg%d_00", n);
                if (!SetPaneText(root, pane, line)) {
                    s_ResultMissing = root;
                    Logging.Log("[botw-coop] minigame : tekstvak %s niet gevonden : Pack/Bootup.pack van de mod is oud ; uitslag alleen in het menu", pane);
                    return;
                }
                std::memcpy(s_Result[n], line, sizeof(line));
            }
        }

        void DecoratePartnerGauge(std::uintptr_t self, int pop) {
            Gauge& gauge = s_Gauges[pop];
            if (!gauge.m_Requested)
                return;
            int slot = -1;
            for (int i = 0; i < GaugeSlots; i++)
                if (Read<std::uint32_t>(self + 0x36d4 + 0x1c * i) == GaugeId + pop) {
                    slot = i;
                    break;
                }
            bool texts = false;
            if (slot >= 0 && Read<std::int32_t>(self + 0x36a0) > slot) {
                const auto animators = Read<std::uintptr_t>(self + 0x36a8);
                if (const auto root = GaugeRoot(self, slot); root != 0) {
                    texts = SetGaugeText(root, "T_HP_00", gauge.m_Life) && SetGaugeText(root, "T_HPFull_00", gauge.m_Max);
                    const auto number = Plausible(animators) ? Read<std::uintptr_t>(animators + 8 * slot) : 0;
                    if (texts && Plausible(number) && Read<std::uintptr_t>(number) == Base() + AnimatorVtable)
                        reinterpret_cast<AnimatorFn>(Read<std::uintptr_t>(Base() + AnimatorVtable + 0xd8))(number);
                    else
                        texts = false;
                }
            }
            const auto now = coop::clock::NowMs();
            char who[16] = "de partner";
            if (pop != 0)
                std::snprintf(who, sizeof(who), "pop %d", pop + 1);
            const int shown = slot >= 0 && texts ? slot : slot >= 0 ? -3 : -1;
            if ((shown != gauge.m_Slot || now - gauge.m_LogAt >= 10000) && s_GaugeLogs < 600) {
                s_GaugeLogs++;
                gauge.m_LogAt = now;
                if (shown >= 0)
                    Logging.Log("[botw-coop] partner in het spel : levensbalk boven %s in vak %d (%d/%d kwarten, %.1f m)",
                        who, slot, gauge.m_Life, gauge.m_Max, static_cast<double>(gauge.m_Distance));
                else if (shown == -3)
                    Logging.Log("[botw-coop] partner in het spel : levensbalk in vak %d maar tekstvakken of animatie niet gevonden : alleen de balk",
                        slot);
                else
                    Logging.Log("[botw-coop] partner in het spel : levensbalk van %s gevraagd (%d/%d kwarten, %.1f m) maar niet gekregen "
                        "(achter de camera, HUD verborgen of 10 dichtere balken)", who, gauge.m_Life, gauge.m_Max, static_cast<double>(gauge.m_Distance));
            }
            gauge.m_Slot = shown;
        }

        HOOK_DEFINE_TRAMPOLINE(PauseInfoUpdateHook) {
            static void Callback(std::uintptr_t self) {
                Orig(self);
                OnPauseMenuInfo(self);
            }
        };

        HOOK_DEFINE_TRAMPOLINE(MapUpdateHook) {
            static void Callback(std::uintptr_t self) {
                Orig(self);
                OnMap(self, s_Map);
            }
        };

        HOOK_DEFINE_TRAMPOLINE(DungeonMapUpdateHook) {
            static void Callback(std::uintptr_t self) {
                Orig(self);
                OnMap(self, s_DungeonMap);
            }
        };

        HOOK_DEFINE_TRAMPOLINE(GaugeUpdateHook) {
            static void Callback(std::uintptr_t self) {
                const bool known = (Enabled() || AnyName() || s_ListOn || s_ResultOn || coop::minigame_menu::HudOn())
                    && HasVtable(self, MainScreen3DVtable, "MainScreen3D (levensbalken)", s_GaugeWarned);
                const bool ours = known && Enabled();
                for (int pop = 0; ours && pop < Pops; pop++)
                    RequestPartnerGauge(self, pop);
                Orig(self);
                for (int pop = 0; ours && pop < Pops; pop++)
                    DecoratePartnerGauge(self, pop);
                if (known) {
                    UpdateNames(self);
                    UpdateList(self);
                    UpdateResult(self);
                }
                coop::notify::UpdateShownText();
            }
        };

    }

    void Install() {
        PauseInfoUpdateHook::InstallAtOffset(PauseInfoUpdate);
        MapUpdateHook::InstallAtOffset(MapUpdate);
        DungeonMapUpdateHook::InstallAtOffset(DungeonMapUpdate);
        GaugeUpdateHook::InstallAtOffset(GaugeUpdate);
        Logging.Log("[botw-coop] partner in het spel : hooks geplaatst (pauzemenu main+0x%lx, kaart main+0x%lx en main+0x%lx, levensbalken main+0x%lx)",
            PauseInfoUpdate, MapUpdate, DungeonMapUpdate, GaugeUpdate);
    }

    void OnFrame() {
        PuppetSample sample;
        sample.m_TimeMs = coop::clock::NowMs();
        sample.m_Valid = Enabled() && coop::remote_actor::PuppetPos(sample.m_Pos);
        s_Puppet[0].Store(sample);
        for (int i = 0; i < coop::pops::Extra; i++) {
            sample.m_Valid = Enabled() && coop::pops::At(i, sample.m_Id, sample.m_Pos);
            s_Puppet[i + 1].Store(sample);
        }
        ClearFrozenList();
    }

}
