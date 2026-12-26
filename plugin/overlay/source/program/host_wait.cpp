#include "host_wait.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "notify.hpp"
#include "saves.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

namespace coop::host_wait {

    namespace {
        std::atomic<bool> s_Met { false };
        std::atomic<int> s_Seconds { 0 };
        std::atomic<bool> s_Saving { false };  /* de melding zegt dat er opgeslagen wordt : alleen als het zo is */
        Save s_Save;
        std::uint64_t s_Since = 0;      /* sinds wanneer dit wachten telt ; 0 : er wordt niet gewacht */
        std::uint64_t s_PostedAt = 0;   /* melding voor het eerst gevraagd ; 0 : nog niet */
        std::uint64_t s_SeenAt = 0;     /* melding voor het laatst in beeld of gevraagd */
        bool s_Paused = false;          /* wij hebben om de pauze gevraagd */

        void Resume() {
            g_Pads.store(Pads::Free, std::memory_order_relaxed);
            if (s_Since != 0) {
                Logging.Log("[botw-coop] host weg : de host is er, het spel gaat verder");
                coop::notify::Cancel(coop::notify::TagHostWait);
                s_Since = s_PostedAt = 0;
                s_Save = Save {}; /* een lopende opslag maakt het spel zelf af */
                s_Saving.store(false, std::memory_order_relaxed);
            }
            /* Minstens een keer, en daarna tot het spel het gedaan heeft. */
            if (s_Paused) {
                coop::game::RequestPause(false);
                s_Paused = (coop::game::PauseReasons() & coop::game::PauseHostWait) != 0;
            }
        }
    }

    void Text(char* out, int cap, bool brief) {
        (brief ? Short : Message)(s_Met.load(std::memory_order_relaxed), s_Seconds.load(std::memory_order_relaxed), coop::config::g_English, out, cap,
            s_Saving.load(std::memory_order_relaxed));
    }

    /* Vijf minuten zonder host : het spel sluit. */
    static void CloseWhenLate(const Rules& rules, std::uint64_t now) {
        const bool saving = s_Save.Running() || coop::saves::SaveBusy() || coop::game::ReadSaveActivity().m_Writing;
        if (!rules.Met() || s_Since == 0 || !CloseNow(s_Since, now, saving))
            return;
        Logging.Log("[botw-coop] host weg : %s", s_Save.Done() ? "je spel is opgeslagen tijdens het wachten"
            : saving ? "het opslaan duurt te lang, niet verder gewacht" : "opslaan lukte niet, de vorige opslag blijft staan");
        /* De launcher sluit Ryujinx als die deze regel leest en het venster toch blijft staan : tekst niet wijzigen. */
        Logging.Log("[botw-coop] host weg : 5 minuten voorbij, het spel sluit nu");
        svcSleepThread(500000000);
        svcExitProcess();
    }

    /* Na elke opslag, van het spel of van ons : is de kopie waaruit het spel opslaat weer los ? Zo niet, dan schrijft elke
       volgende opslag oude inhoud. Vast telt pas na een seconde : dan is het geen opslag die net begint. */
    static void WatchSaves(std::uint64_t now) {
        static bool s_WasActive = false;
        static std::uint64_t s_CheckAt = 0;
        const bool active = coop::game::ReadSaveActivity().m_Active;
        if (s_WasActive && !active)
            s_CheckAt = now + 1000;
        s_WasActive = active;
        if (active || s_CheckAt == 0 || now < s_CheckAt)
            return;
        s_CheckAt = 0;
        Logging.Log("[botw-coop] opslag klaar : %s", coop::game::SaveSnapshotStuck() ? "kopie staat nog VAST (fout)" : "kopie is weer los");
    }

    void OnFrame() {
        static Rules s_Rules;
        const std::uint64_t now = coop::clock::NowMs();
        const bool connected = g_Connected.load(std::memory_order_acquire);
        if (!coop::game::IsSupported())
            return;
        WatchSaves(now);
        if (!s_Rules.Away(now, connected, g_Host.load(std::memory_order_relaxed), coop::config::g_RoleGuest)) {
            Resume();
            return;
        }
        /* Nooit midden in een laadscherm, filmpje, gesprek of opslag : dan wachten, met de knoppen vrij. Staat het spel al
           stil, dan blijft het zo. */
        const std::uint32_t reasons = coop::game::PauseReasons();
        const bool wasSaving = s_Save.Running();
        const bool askSave = s_Since != 0 && s_Save.Step(now, coop::saves::ReadEvents().m_Committed, coop::game::ReadSaveActivity().m_Active);
        if (wasSaving && !s_Save.Running())
            Logging.Log("[botw-coop] host weg : %s", s_Save.Done() ? "opgeslagen" : "opslag niet vastgelegd");
        s_Saving.store(s_Save.Running(), std::memory_order_relaxed);
        /* Onze eigen opslag is geen reden om de knoppen weer vrij te geven. */
        const bool canStop = coop::game::IsWorldReady() && !coop::cutscene::IsEventActive() && (wasSaving || !coop::saves::SaveBusy())
            && (reasons & coop::game::PauseGroundLoading) == 0;
        if (!canStop) {
            if ((reasons & coop::game::PauseHostWait) == 0)
                g_Pads.store(Pads::Free, std::memory_order_relaxed);
            else
                CloseWhenLate(s_Rules, now); /* filmpje begon net bij de pauze : anders zit hij hier vast */
            return;
        }
        const bool menu = (reasons & coop::game::PauseMenu) != 0;
        if (s_Since == 0) {
            s_Since = now;
            s_Met.store(s_Rules.Met(), std::memory_order_relaxed);
            s_Save.Begin(coop::saves::ReadEvents().m_Committed);
            Logging.Log("[botw-coop] host weg : %s, het spel gaat stilstaan%s", s_Rules.Met() ? "de host viel weg" : "de host is er nog niet",
                menu ? " (menu open : eerst sluiten)" : "");
        }
        g_Pads.store(menu ? Pads::MenuOnly : Pads::None, std::memory_order_relaxed);
        s_Seconds.store(SecondsLeft(s_Since, now), std::memory_order_relaxed);
        /* Opslaan voordat het spel stilstaat. Was de host er deze keer nog niet, dan is er niets te bewaren en sluit het spel
           ook niet. Menu open : de speler sluit het zelf ; staat het er in de laatste minuut nog, dan ook zo opslaan. */
        if (askSave && s_Rules.Met() && (!menu || now - s_Since >= CloseMs - SaveMenuMs)) {
            s_Save.Answer(now, coop::game::RequestAutoSave());
            s_Saving.store(s_Save.Running(), std::memory_order_relaxed);
        }
        if (!menu) {
            /* Eerst de melding, dan pas de pauze. Hij blijft staan (notify.cpp) ; raakt hij toch weg, dan komt hij terug. */
            const bool shown = coop::notify::IsStanding(coop::notify::TagHostWait);
            if (shown)
                s_SeenAt = now;
            if (s_PostedAt == 0 || now - s_SeenAt >= AgainMs) {
                char text[64];
                Text(text, sizeof(text));
                coop::notify::Cancel(coop::notify::TagHostWait); /* een vorige die nog wacht : oude tijd */
                coop::notify::Post(text, coop::notify::TagHostWait);
                s_SeenAt = now;
                if (s_PostedAt == 0)
                    s_PostedAt = now;
            }
            const bool saveFirst = s_Save.Running() || (s_Rules.Met() && !s_Save.Done() && now - s_Since < SaveFirstMs);
            if ((reasons & coop::game::PauseHostWait) == 0 && !saveFirst && (s_Paused || shown || now - s_PostedAt >= BannerMs)) {
                const bool ok = coop::game::RequestPause(true);
                if (ok && !s_Paused)
                    Logging.Log("[botw-coop] host weg : pauze gevraagd, melding %s", shown ? "in beeld" : "NIET in beeld");
                s_Paused |= ok;
            }
        }
        CloseWhenLate(s_Rules, now);
    }

}
