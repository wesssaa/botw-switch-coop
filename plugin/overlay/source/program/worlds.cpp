#include "worlds.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "flags.hpp"
#include "game.hpp"
#include "minigame_guard.hpp"
#include "notify.hpp"
#include "saves.hpp"
#include "tpa.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cstdio>
#include <cstring>

using coop::config::Tr;

namespace coop::worlds {

    namespace {

        /* Van de server, netwerkdraad -> speldraad. */
        std::atomic<bool> s_Cap { false };
        std::atomic<std::uint64_t> s_OpenedMs { 0 };       /* 0 : geen verbinding */
        constexpr std::uint64_t OldServerMs = 3000;        /* dan nog geen CAP WRLD : een oudere server, alles zoals vroeger */
        std::atomic<std::uint64_t> s_World { 0 };
        std::atomic<int> s_Status { -1 };                  /* -1 : nog geen antwoord */
        std::atomic<std::uint32_t> s_StatusLoad { 0 };     /* spelstand waar het antwoord bij hoort */

        /* Van de spelstand, speldraad -> netwerkdraad. */
        std::atomic<std::uint64_t> s_Mark { 0 };
        std::atomic<int> s_Real { -1 };                    /* torens, schrijnen en Beesten ; -1 : nog niet bekend */
        std::atomic<std::uint32_t> s_Load { 0 };
        std::atomic<bool> s_InWorld { false };               /* in de wereld, en zeker geen nieuw spel onder een oud kenmerk */
        std::atomic<int> s_OwnAnswer { -1 };
        std::atomic<bool> s_Rejoin { false };

        /* Alleen netwerkdraad : wat er over deze verbinding al gemeld is. */
        bool s_Told = false;
        std::uint64_t s_ToldMark = 0;
        int s_ToldReal = -1;
        std::uint32_t s_ToldLoad = 0;
        std::atomic<bool> s_ToldClosed { false };           /* over deze verbinding gemeld dat er even niets gedeeld wordt */

    }

    void OnConnection(bool open) {
        s_OpenedMs.store(open ? coop::clock::NowMs() | 1 : 0, std::memory_order_release);
        s_Cap.store(false, std::memory_order_release);
        s_Status.store(-1, std::memory_order_release);
        s_OwnAnswer.store(-1, std::memory_order_relaxed);
        s_Told = false;
        s_ToldClosed.store(false, std::memory_order_release);
    }

    bool OnLine(const char* line) {
        std::uint64_t world = 0;
        if (std::strncmp(line, "CAP WRLD 1 ", 11) == 0) {
            if (!world_rules::ReadId(line + 11, world))
                return true;
            s_World.store(world, std::memory_order_release);
            s_Cap.store(true, std::memory_order_release);
            Logging.Log("[botw-coop] wereld : de server heeft wereld %016lx", world);
            return true;
        }
        if (std::strncmp(line, "WRLD ", 5) == 0) {
            const int status = line[5] - '0';
            if (status < world_rules::Apart || status > world_rules::AskStart || line[6] != ' ' || !world_rules::ReadId(line + 7, world))
                return true;
            /* Intussen iets anders geladen : dit antwoord ging over de vorige spelstand, de volgende melding is al onderweg. */
            if (s_ToldLoad != s_Load.load(std::memory_order_acquire))
                return true;
            s_World.store(world, std::memory_order_release);
            s_StatusLoad.store(s_ToldLoad, std::memory_order_relaxed);
            s_Status.store(status, std::memory_order_release);
            static constexpr const char* Names[] = { "hoort niet bij deze spelstand, er wordt niets gedeeld", "hoort bij deze spelstand",
                "heeft al voortgang, vraag of deze nieuwe spelstand die overneemt", "is een andere, vraag of deze spelstand toch meedoet",
                "kent deze spelstand van vroeger, vraag of hij erbij hoort", "is oud en onze spelstand nieuw, vraag of we verdergaan",
                "is nog leeg, vraag of we met deze voortgang beginnen" };
            Logging.Log("[botw-coop] wereld : %016lx %s", world, Names[status]);
            return true;
        }
        return false;
    }

    int TakeLine(char* out, std::size_t size) {
        if (!s_Cap.load(std::memory_order_acquire))
            return 0;
        const std::uint32_t load = s_Load.load(std::memory_order_acquire);
        /* In een minigame : geen kenmerk en "nog niet bekend". De server deelt dan niets met ons en vraagt ook niets. */
        const bool closed = coop::minigame_guard::Isolated();
        const std::uint64_t mark = closed ? 0 : s_Mark.load(std::memory_order_acquire);
        const int real = closed ? -1 : s_Real.load(std::memory_order_acquire);
        /* Klopt het kenmerk, dan is de voortgang niet nodig ; anders pas vragen als die bekend is. */
        const bool ours = mark != 0 && mark == s_World.load(std::memory_order_acquire);
        const int tell = ours ? -1 : real;
        if (!s_Told || s_ToldLoad != load || s_ToldMark != mark || (tell >= 0 && s_ToldReal < 0)
            || closed != s_ToldClosed.load(std::memory_order_relaxed)) {
            if (s_ToldMark != mark)
                for (coop::flags::Change c; coop::flags::g_Outgoing.Pop(c);) { } /* nog van een andere wereld */
            s_Told = true;
            s_ToldLoad = load;
            s_ToldMark = mark;
            s_ToldReal = tell;
            s_ToldClosed.store(closed, std::memory_order_release); /* de regel gaat hierna meteen weg */
            s_Status.store(-1, std::memory_order_release);
            return std::snprintf(out, size, "WRLD %016lx %d\n", mark, tell);
        }
        if (const int answer = s_OwnAnswer.exchange(-1, std::memory_order_acq_rel); answer >= 0)
            return std::snprintf(out, size, "WRLA %d\n", answer);
        return 0;
    }

    bool ClosedKnown() {
        return s_OpenedMs.load(std::memory_order_acquire) == 0 || s_ToldClosed.load(std::memory_order_acquire);
    }

    bool CanClose() { return s_OpenedMs.load(std::memory_order_acquire) == 0 || s_Cap.load(std::memory_order_acquire); }

    bool Shared() {
        if (coop::minigame_guard::Isolated())
            return false;
        if (!s_Cap.load(std::memory_order_acquire)) {
            const std::uint64_t opened = s_OpenedMs.load(std::memory_order_acquire);
            return opened == 0 || coop::clock::NowMs() - opened > OldServerMs;
        }
        return (s_InWorld.load(std::memory_order_acquire) && s_Status.load(std::memory_order_acquire) == world_rules::Open
                && s_StatusLoad.load(std::memory_order_acquire) == s_Load.load(std::memory_order_acquire)
                && s_Mark.load(std::memory_order_acquire) == s_World.load(std::memory_order_acquire));
    }

    bool Known() { return s_Cap.load(std::memory_order_acquire); }

    bool Apart() {
        if (coop::minigame_guard::Isolated())
            return true;
        const int status = s_Status.load(std::memory_order_acquire);
        return s_Cap.load(std::memory_order_acquire) && status >= 0 && status != world_rules::Open;
    }

    bool TakeRejoin() { return s_Rejoin.exchange(false, std::memory_order_acq_rel); }

    void OnFrame() {
        static world_rules::Progress s_Known;
        static std::uint32_t s_KnownLoad = 0;
        static int s_Handled = -1;                /* laatst verwerkte antwoord, voor de vraag en de meldingen */
        static std::uint64_t s_NoWorld = 0;       /* bij deze wereld zei de speler nee ... */
        static std::uint32_t s_NoLoad = 0;        /* ... met deze spelstand : na opnieuw verbinden niet nog eens vragen */

        std::uint32_t load = 0;
        world_rules::Progress saved;
        std::uint64_t mark = coop::saves::WorldMark(load, saved);
        const bool changed = load != s_KnownLoad;
        /* Het lezen van een spelstand begint voor het laadscherm : tot dat er is staat de vorige wereld er nog. */
        static bool s_OldWorld = false;
        s_OldWorld |= changed;
        if (changed) {
            s_KnownLoad = load;
            s_Known = saved;
        }
        world_rules::Progress now;
        const bool read = coop::flags::ReadProgress(now);
        s_OldWorld &= read;
        const bool known = read && !s_OldWorld;
        if (known) {
            if (world_rules::IsNewGame(s_Known, now)) {
                Logging.Log("[botw-coop] wereld : nieuw spel begonnen (%d/%d vlaggen, was %d/%d)%s", now.m_Real, now.m_Flags, s_Known.m_Real,
                    s_Known.m_Flags, mark != 0 ? ", het kenmerk van de vorige spelstand vervalt" : "");
                coop::saves::NewGame(); /* ook een nieuw nummer, dus een eerder antwoord telt niet meer */
                mark = coop::saves::WorldMark(load, saved);
                s_KnownLoad = load;
            }
            s_Known = now;
            coop::saves::SetWorldProgress(now, load);
        }
        /* Volgorde : eerst wat erbij hoort, dan pas het nummer van de spelstand. */
        s_Mark.store(mark, std::memory_order_release);
        s_Real.store(known ? now.m_Real : -1, std::memory_order_release);
        s_Load.store(load, std::memory_order_release);
        s_InWorld.store(known, std::memory_order_release);

        const std::uint64_t world = s_World.load(std::memory_order_acquire);
        const int status = s_Cap.load(std::memory_order_acquire) && s_StatusLoad.load(std::memory_order_acquire) == load
            ? s_Status.load(std::memory_order_acquire) : -1;
        if (status == world_rules::Open && mark != world && known && coop::saves::SetWorldMark(world, load)) {
            s_Mark.store(world, std::memory_order_release);
            s_Rejoin.store(true, std::memory_order_release);
            Logging.Log("[botw-coop] wereld : deze spelstand hoort nu bij %016lx, opnieuw verbinden", world);
        }
        if (status == s_Handled)
            return;
        s_Handled = status;
        const bool ask = status > world_rules::Open, refused = s_NoWorld == world && s_NoLoad == load;
        coop::tpa::AskWorld(ask && !refused ? status : 0);
        if (ask && refused) {
            s_OwnAnswer.store(0, std::memory_order_release);
        } else if (status == world_rules::Apart && known && (s_NoWorld != world || s_NoLoad != load)) {
            s_NoWorld = world;
            s_NoLoad = load;
            coop::notify::Post(Tr("Met deze save wordt niets gedeeld", "Nothing is shared with this save"));
        }
    }

    void Answer(bool yes) {
        s_OwnAnswer.store(yes ? 1 : 0, std::memory_order_release);
        Logging.Log("[botw-coop] wereld : vraag beantwoord met %s", yes ? "ja" : "nee");
    }

}
