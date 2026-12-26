#include "minigame_guard.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "flags.hpp"
#include "game.hpp"
#include "minigame_save_rules.hpp"
#include "notify.hpp"
#include "saves.hpp"

#include "warp.hpp"
#include "worlds.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>

/* De regels staan in minigame_save_rules.hpp, met de proef tools/test_minigame_save.cpp. */
namespace coop::minigame_guard {

    namespace {
        namespace rules = coop::minigame_save;

        std::atomic<Step> s_Step { Step::Idle };
        std::atomic<bool> s_Isolated { false };
        rules::Guard s_Guard;
        rules::Belongings s_Before;
        rules::Bows s_BowsBefore, s_BowsSaved;     /* bij het vragen om op te slaan, en toen de save vastlag */
        std::uint64_t s_UnknownSince = 0;

        constexpr std::uint32_t Crc32(const char* text) {
            std::uint32_t crc = 0xffffffffu;
            for (; *text != '\0'; text++) {
                crc ^= static_cast<unsigned char>(*text);
                for (int i = 0; i < 8; i++)
                    crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xedb88320u : 0);
            }
            return ~crc;
        }

        rules::Bows ReadBows() {
            static coop::game::PouchEntry s_Bag[rules::Bows::Max];
            rules::Bows bows;
            const int count = coop::game::ReadPouch(s_Bag, rules::Bows::Max, 1u << 1);
            for (int i = 0; i < count; i++)
                if (const auto& e = s_Bag[i]; e.m_InInventory)
                    bows.Add({ Crc32(e.m_Name), e.m_Value, e.m_Bonus.m_Flags, e.m_Bonus.m_Value });
            return bows;
        }

        /* Hetzelfde als voor het opslaan, of als toen de save vastlag : het spel werkt de boog in zijn hand bij het opslaan nog bij. */
        void LogBows(const char* when) {
            const auto now = ReadBows();
            const auto& was = s_BowsSaved.Same(now) ? s_BowsSaved : s_BowsBefore;
            Logging.Log("[botw-coop] minigame : bogen %s, %d voor en %d na, samen %d en %d heel, %d anders of weg : %s", when, was.m_Count, now.m_Count, was.Life(),
                now.Life(), was.Missing(now), was.Same(now) ? "alles gelijk (aantal, soort, slijtage en bonus)" : "NIET GELIJK");
        }

        rules::Belongings ReadBelongings() {
            constexpr int Max = 512;
            static coop::game::PouchEntry s_Pouch[Max];
            rules::Belongings b;
            std::int32_t rupees = 0;
            coop::game::Maxima maxima;
            const int count = coop::game::ReadPouch(s_Pouch, Max);
            if (count <= 0 || count >= Max || !coop::flags::ReadSavedS32(Crc32("CurrentRupee"), rupees)
                || !coop::game::ReadPlayerMaxima(maxima))
                return b;
            /* De vlaggen gaan de save in. Speelt het spel (nog) met iets anders, dan weten we het niet zeker. */
            b.m_Hearts = maxima.m_Hearts;
            b.m_Stamina = maxima.m_Stamina;
            b.m_Rupees = rupees;
            for (int i = 0; i < count; i++) {
                const auto& e = s_Pouch[i];
                if (!e.m_InInventory)
                    continue;
                b.m_Items++;
                b.m_Pouch += rules::ItemHash(e.m_Name, e.m_Type, e.m_Value, e.m_Bonus.m_Flags, e.m_Bonus.m_Value);
            }
            b.m_Known = maxima.Settled();
            return b;
        }

        Step StepOf(rules::Phase phase) {
            using rules::Phase;
            switch (phase) {
                case Phase::Idle: return Step::Idle;
                case Phase::Asking: case Phase::Committing: case Phase::Closing: return Step::Saving;
                case Phase::Ready: return Step::Ready;
                case Phase::Refused: return Step::Refused;
                default: return Step::Restoring;
            }
        }

        void LogMaxima(const char* when) {
            coop::game::Maxima m;
            coop::game::ReadPlayerMaxima(m);
            int life = 0, maxLife = 0;
            std::uintptr_t at = 0;
            coop::game::GetPlayerLife(life, maxLife, at);
            Logging.Log("[botw-coop] minigame : %s, spelgegevens %d kwart en stamina %d, in gebruik %d en %d, leven %d", when, m.m_Hearts, m.m_Stamina,
                m.m_UsedHearts, m.m_UsedStamina, life);
        }

        const char* PhaseName(rules::Phase phase) {
            constexpr const char* Names[] = { "klaar", "mag het spel opslaan ?", "wachten tot de save vastligt", "save dicht, server op de hoogte brengen",
                "de minigame mag beginnen", "geweigerd, er is niets veranderd", "gewone save laden", "gelezen, wachten op de wereld",
                "TERUGLADEN LUKT NIET, alles blijft dicht" };
            return Names[static_cast<int>(phase)];
        }

        rules::Why WhyNot(bool worldReady) {
            using rules::Why;
            std::int32_t autoSave = 1;
            if (!coop::saves::Active())
                return Why::NoSave;
            if (!coop::worlds::CanClose())
                return Why::OldServer;
            if (coop::flags::ReadSavedS32(Crc32("AutoSaveOnOff"), autoSave) && autoSave == 0)
                return Why::AutoOff;       /* zijn eigen instelling : die zetten wij nooit om */
            if (!worldReady || coop::warp::IsBusy())
                return Why::Loading;
            if (coop::game::IsPouchTemporary())
                return Why::Pouch;
            if (coop::cutscene::IsEventActive())
                return Why::Event;
            if (coop::game::PauseReasons() != 0)
                return Why::Menu;
            return coop::game::IsSaveBlocked() ? Why::Blocked : Why::None;
        }

        rules::In Read() {
            rules::In in;
            in.m_Now = coop::clock::NowMs();
            in.m_WorldReady = coop::game::IsWorldReady();
            in.m_SaveBusy = coop::saves::SaveBusy() || coop::game::ReadSaveActivity().m_Active;
            if (s_Guard.Now() == rules::Phase::Asking) {
                in.m_Why = WhyNot(in.m_WorldReady);
                in.m_CanStart = in.m_Why == rules::Why::None;
            }
            in.m_ServerKnows = coop::worlds::ClosedKnown();
            coop::world_rules::Progress progress;
            coop::saves::WorldMark(in.m_World, progress); /* voor de tellers, zie In */
            const auto events = coop::saves::ReadEvents();
            in.m_Commits = events.m_Committed;
            in.m_CommittedSlot = events.m_CommittedSlot;
            in.m_Reads = events.m_Loaded;
            in.m_ReadSlot = events.m_LoadedSlot;
            return in;
        }

        void LogWhy() {
            constexpr const char* Names[] = { "niets", "laden of reizen", "filmpje of gesprek", "menu of pauze", "er wordt nog opgeslagen", "opslaan is hier geblokkeerd",
                "het spel zegt nee", "tijdelijke tas", "automatisch opslaan staat uit", "oude server", "geen co-op-save" };
            static rules::Why s_Shown = rules::Why::None;
            const auto why = s_Guard.Now() == rules::Phase::Asking || s_Guard.Now() == rules::Phase::Refused ? s_Guard.Reason() : rules::Why::None;
            if (why != s_Shown && why != rules::Why::None)
                Logging.Log("[botw-coop] minigame : opslaan %s, reden : %s", s_Guard.Now() == rules::Phase::Refused ? "kan niet" : "moet even wachten", Names[static_cast<int>(why)]);
            s_Shown = why;
        }

        void Publish() {
            LogWhy();
            static rules::Phase s_Shown = rules::Phase::Idle;
            const auto phase = s_Guard.Now();
            if (phase != s_Shown)
                Logging.Log("[botw-coop] minigame : %s (punt %d)", PhaseName(phase), s_Guard.Slot());
            s_Shown = phase;
            s_Isolated.store(s_Guard.Isolated(), std::memory_order_release);
            s_Step.store(StepOf(phase), std::memory_order_release);
        }

        void Perform(rules::Do what, const rules::In& in) {
            switch (what) {
                case rules::Do::AskSave:
                    s_Before = ReadBelongings();
                    s_BowsBefore = s_BowsSaved = ReadBows();
                    LogMaxima("voor het opslaan");
                    s_Guard.Saved(in.m_Now, s_Before.m_Known && coop::game::RequestAutoSave(true));
                    break;
                case rules::Do::Isolate:
                    coop::saves::SetReadOnly(true);
                    s_BowsSaved = ReadBows();
                    break;
                case rules::Do::AskLoad:
                    coop::game::RequestLoad(s_Guard.Slot());
                    break;
                case rules::Do::Compare: {
                    const auto now = ReadBelongings();
                    if (!now.m_Known) {
                        if (s_UnknownSince == 0) {
                            s_UnknownSince = in.m_Now;
                            LogMaxima("geladen, nog niet zeker");
                        }
                        /* Het spel hoort de kopie zelf te vullen. Na 5 s doen wij het, met zijn eigen functies. */
                        coop::game::Maxima maxima;
                        if (in.m_Now - s_UnknownSince > 5000 && coop::game::ReadPlayerMaxima(maxima) && !maxima.Settled())
                            coop::game::DropTemporaryVitals();
                        if (in.m_Now - s_UnknownSince < 20000)
                            break;
                    }
                    s_UnknownSince = 0;
                    LogMaxima("geladen");
                    const bool same = now == s_Before;
                    Logging.Log("[botw-coop] minigame : terug, stamina %d = %d, harten %d = %d, rupees %d = %d, voorwerpen %d = %d, inhoud %s : %s",
                        s_Before.m_Stamina, now.m_Stamina, s_Before.m_Hearts, now.m_Hearts, s_Before.m_Rupees, now.m_Rupees, s_Before.m_Items,
                        now.m_Items, now.m_Pouch == s_Before.m_Pouch ? "gelijk" : "ANDERS", same ? "klopt" : "KLOPT NIET, niets opslaan of delen");
                    LogBows("teruggeladen");
                    Perform(s_Guard.Compared(in, same), in);
                    break;
                }
                case rules::Do::Release:
                    coop::saves::SetReadOnly(false);
                    s_UnknownSince = 0;
                    if (s_Guard.OwnLoad())
                        Logging.Log("[botw-coop] minigame : er is zelf een andere save geladen, die telt (%d bogen, was %d)", ReadBows().m_Count, s_BowsBefore.m_Count);
                    break;
                case rules::Do::Warn:
                    coop::notify::Post(coop::config::Tr("Je save is veilig: laad hem of sluit het spel", "Your save is safe: load it or close the game"));
                    Logging.Log("[botw-coop] minigame : melding, %s", s_Guard.GaveUp() ? "twee keer geladen en twee keer anders, wachten op de speler" : "het spel laadt niet");
                    break;
                case rules::Do::Nothing:
                    break;
            }
        }
    }

    Step Now() { return s_Step.load(std::memory_order_acquire); }
    bool Isolated() { return s_Isolated.load(std::memory_order_acquire); }

    const char* Reason() {
        using rules::Why;
        using coop::config::Tr;
        if (Now() != Step::Refused && (s_Guard.Now() != rules::Phase::Asking || s_Guard.Reason() == Why::None))
            return "";
        switch (s_Guard.Reason()) {
            case Why::Loading: return Tr("Kan nu niet: het spel is nog aan het laden", "Not now: the game is still loading");
            case Why::Event: return Tr("Kan nu niet: er loopt een gesprek of filmpje", "Not now: a talk or cutscene is running");
            case Why::Menu: return Tr("Kan nu niet: sluit eerst het menu", "Not now: close the menu first");
            case Why::Saving: return Tr("Kan nu niet: het spel slaat nog op", "Not now: the game is still saving");
            case Why::Blocked: return Tr("Het spel laat je hier niet opslaan", "The game does not let you save here");
            case Why::Pouch: return Tr("Kan niet in een proef met een eigen tas", "Not in a trial with its own inventory");
            case Why::AutoOff: return Tr("Zet eerst automatisch opslaan aan (opties)", "Turn on autosave in the options first");
            case Why::OldServer: return Tr("De server is te oud voor minigames", "The server is too old for minigames");
            case Why::NoSave: return Tr("Kan nu niet: geen co-op-save geladen", "Not now: no co-op save is loaded");
            default: return Tr("Opslaan lukt nu niet, probeer het zo weer", "Saving fails right now, try again soon");
        }
    }

    void Enter() {
        s_Guard.Enter();
        Publish();
    }

    void Leave() {
        s_Guard.Leave();
        Publish();
    }

    void OnFrame() {
        if (s_Guard.Now() == rules::Phase::Idle || !coop::game::IsSupported())
            return;
        const auto in = Read();
        const auto what = s_Guard.Step(in);
        /* Eerst dicht, dan pas het bestand ; en bij het opengaan andersom : nooit delen terwijl de save nog dicht is. */
        if (what != rules::Do::Release)
            Publish();
        Perform(what, in);
        Publish();
    }

}
