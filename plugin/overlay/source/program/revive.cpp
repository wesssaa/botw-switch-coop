#include "revive.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "notify.hpp"
#include "players.hpp"
#include "session.hpp"
#include "status.hpp"
#include "test_switch.hpp"
#include "warp_look.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include "net_probe.hpp"

using coop::config::Tr;

/* Meldingen worden bewust afgekapt (balk van max. 46 tekens). */
#pragma GCC diagnostic ignored "-Wformat-truncation"

namespace coop::revive {

    namespace {
        /*
         * tryRevive(player) -> bool, BOTW 1.9.0. D'apres botw-coop (reverse-engineering.md, « Link
         * while down » et paragraphe sur le gestionnaire de degats ; reecrit ici). Reverifie sur notre
         * image de main 1.9.0 (2026-11-14) : debut de fonction a 0xcead24 (sub sp / stp x29, x30) ;
         * un seul appel, a 0xca93f8, juste apres « vie <= 0 » (ldr w8, [x0] ; cmp w8, #0 ; b.gt) ;
         * s'il renvoie faux, saut a 0xca9b84 (chemin du Game Over).
         */
        constexpr std::uintptr_t TryRevive = 0xcead24;
        constexpr int ReviveLife = 12; /* quarts de cœur : 3 cœurs */

        int s_Revives = 0;

        void Start(std::atomic<std::uint64_t>& clock, int seconds) {
            clock.store(seconds > 0 ? coop::clock::NowMs() + static_cast<std::uint64_t>(seconds) * 1000 : 0, std::memory_order_release);
        }

        int Left(const std::atomic<std::uint64_t>& clock) {
            const std::uint64_t until = clock.load(std::memory_order_acquire), now = coop::clock::NowMs();
            return until > now ? static_cast<int>((until - now + 999) / 1000) : 0;
        }

        /* Klok van elke andere speler, op verbindingsnummer. */
        struct Clock {
            std::atomic<int> m_Id { 0 };
            std::atomic<std::uint64_t> m_ReadyMs { 0 };
        };
        Clock s_Clocks[coop::players::Max + 1];

        int LeftOf(int id) {
            for (const Clock& c : s_Clocks)
                if (id > 0 && c.m_Id.load(std::memory_order_acquire) == id)
                    return Left(c.m_ReadyMs);
            return 0;
        }

        void StartFor(int id, int seconds) {
            if (id <= 0)
                return;
            for (Clock& c : s_Clocks)
                if (c.m_Id.load(std::memory_order_acquire) == id)
                    return Start(c.m_ReadyMs, seconds);
            if (seconds <= 0)
                return;
            for (Clock& c : s_Clocks)
                if (int old = c.m_Id.load(std::memory_order_relaxed);
                    (old == 0 || Left(c.m_ReadyMs) == 0) && c.m_Id.compare_exchange_strong(old, id))
                    return Start(c.m_ReadyMs, seconds);
        }

        /* Alleen een getal voor het logboek : -1 als de partner in een andere wereld is (schrijn, laadscherm). */
        int PartnerDistance() {
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            coop::game::PlayerState st;
            if (!coop::session::g_Remote.Snapshot(prev, last, updates) || !coop::game::ReadPlayer(st))
                return -1;
            const float dx = last.m_Mtx[3] - st.m_Pos[0], dy = last.m_Mtx[7] - st.m_Pos[1], dz = last.m_Mtx[11] - st.m_Pos[2];
            return static_cast<int>(std::sqrt(dx * dx + dy * dy + dz * dz));
        }

        /* De partner redt over de hele wereld : verbonden en levend is genoeg, ook in een schrijn, menu of laadscherm.
           g_RemoteLifeFrom gaat pas naar 0 bij BYE of een verbroken verbinding ; het leven is het laatst gemelde. */
        bool PartnerCanSave(const char*& why) {
            if (!coop::config::g_Revive) {
                why = "instelling revive=0";
                return false;
            }
            if (coop::status::g_RemoteLifeFrom.load() == 0) {
                why = "geen partner verbonden";
                return false;
            }
            if (coop::status::g_RemoteLife.load() <= 0) {
                why = "partner is zelf dood";
                return false;
            }
            if (LeftOf(coop::status::g_RemoteLifeFrom.load()) > 0) {
                why = "de partner heeft net al iemand gered";
                return false;
            }
            return true;
        }

        /* Drie of vier spelers : de dichtstbijzijnde die leeft en mag redden ; is er niemand in onze scene, dan het laagste nummer.
           0 : niemand. */
        int PickSaver(const char*& why, int& dist) {
            dist = -1;
            if (!coop::config::g_Revive) {
                why = "instelling revive=0";
                return 0;
            }
            coop::game::PlayerState st;
            const bool placed = coop::game::ReadPlayer(st);
            const auto stage = coop::game::ReadLoadedStage();
            const std::uint64_t now = coop::clock::NowMs();
            int best = 0, bestNumber = 0;
            float bestAway = 0.0f;
            bool alive = false;
            for (int i = 0; i < coop::players::Max; i++) {
                coop::players::Info info;
                coop::players::Life life;
                if (!coop::players::g_Table.At(i, info) || !coop::players::g_Table.LastLife(i, life) || life.m_Life <= 0)
                    continue;
                alive = true;
                if (LeftOf(info.m_Id) > 0)
                    continue;
                float away = 1e9f;
                coop::players::Spot spot;
                if (placed && stage.m_Revision != 0 && coop::players::g_Table.SpotAt(i, stage.m_Key, now, spot)) {
                    const float dx = spot.m_Pos[0] - st.m_Pos[0], dy = spot.m_Pos[1] - st.m_Pos[1], dz = spot.m_Pos[2] - st.m_Pos[2];
                    away = std::sqrt(dx * dx + dy * dy + dz * dz);
                }
                if (best == 0 || away < bestAway || (away == bestAway && info.m_Number < bestNumber)) {
                    best = info.m_Id;
                    bestNumber = info.m_Number;
                    bestAway = away;
                }
            }
            if (best == 0)
                why = alive ? "iedereen die leeft heeft net al iemand gered" : "de anderen zijn zelf dood";
            else if (bestAway < 1e8f)
                dist = static_cast<int>(bestAway);
            return best;
        }

        HOOK_DEFINE_TRAMPOLINE(TryReviveHook) {
            static bool Callback(std::uintptr_t player) {
                g_LastReviveCallMs.store(coop::clock::NowMs());
#ifdef COOP_TEST_KIT
                const bool luck = !coop::test_switch::g_NoLuck.load(std::memory_order_acquire); /* testwereld heeft 999 feeen */
#else
                constexpr bool luck = true;
#endif
                if (luck && Orig(player)) {
                    Logging.Log("[botw-coop] redding : Link gered door het spel (fee of Mipha's Gratie)");
                    return true;
                }
                const bool many = coop::players::Many();
                int dist = -1;
                const char* why = "";
                int saver = 0;
                if (many)
                    saver = PickSaver(why, dist);
                else {
                    dist = PartnerDistance();
                    if (PartnerCanSave(why))
                        saver = coop::status::g_RemoteLifeFrom.load();
                }
                int life = -1, maxLife = -1;
                std::uintptr_t lifePtr = 0;
                if (saver == 0 || !coop::game::GetPlayerLife(life, maxLife, lifePtr) || lifePtr == 0) {
                    Logging.Log("[botw-coop] redding : geweigerd (%s, afstand %d m, leven van de partner %d kwart, zijn klok %d s) -> Game Over",
                        why, dist, coop::status::g_RemoteLife.load(), PartnerLeft());
                    return false;
                }
                const int restored = maxLife > 0 && maxLife < ReviveLife ? maxLife : ReviveLife;
                *reinterpret_cast<int*>(lifePtr) = restored;
                /* Zijn klok, niet de onze ; de relay bevestigt hem met RCLK. */
                StartFor(saver, coop::config::g_ReviveDelayS);
                s_Revives++;
                Logging.Log("[botw-coop] redding : Link gered door de partner (J%d op %d m), leven %d -> %d kwart (nr.%d)",
                    saver, dist, life, restored, s_Revives);
                char msg[64];
                std::snprintf(msg, sizeof(msg), Tr("Gered door %s!", "Saved by %s!"), coop::net_probe::Name(saver).c);
                coop::notify::Post(msg);
                g_SavedBy.store(saver, std::memory_order_relaxed);
                coop::warp_look::HealOwn();
                g_PendingSaved.store(dist < 0 ? 0 : dist);
                return true;
            }
        };
    }

    int OwnLeft() { return Left(g_OwnReadyMs); }

    int PartnerLeft() {
        int least = -1;
        coop::players::Info info;
        for (int i = 0; i < coop::players::Max; i++)
            if (coop::players::g_Table.At(i, info))
                if (const int left = LeftOf(info.m_Id); least < 0 || left < least)
                    least = left;
        return least < 0 ? 0 : least;
    }

    void OnClock(int id, int seconds) {
        if (seconds < 0 || seconds > 3600)
            return;
        const bool own = id == coop::session::g_LocalId;
        const int before = own ? OwnLeft() : LeftOf(id);
        if (own)
            Start(g_OwnReadyMs, seconds);
        else
            StartFor(id, seconds);
        if (seconds != 0 || before != 0)
            Logging.Log("[botw-coop] redding : klok van %s (J%d) staat op %d s (relay)", own ? "ons" : "de partner", id, seconds);
    }

    void OnSaved() {
        /* Een relay met RCLK stuurde de klok al ; een oudere niet. */
        if (OwnLeft() == 0)
            Start(g_OwnReadyMs, coop::config::g_ReviveDelayS);
    }

    void OnPartnerGone(int id) {
        for (Clock& c : s_Clocks)
            if (id == 0 || c.m_Id.load(std::memory_order_relaxed) == id) {
                c.m_ReadyMs.store(0, std::memory_order_release);
                c.m_Id.store(0, std::memory_order_release);
            }
    }

    void Install() {
        TryReviveHook::InstallAtOffset(TryRevive);
        Logging.Log("[botw-coop] redding : hook geplaatst op main+0x%lx", TryRevive);
    }

}
