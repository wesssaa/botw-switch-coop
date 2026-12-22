#include "revive.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "notify.hpp"
#include "session.hpp"
#include "status.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include "net_probe.hpp"
#include "pvp.hpp"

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
            const std::uint64_t pvp = coop::pvp::g_LastHitMs.load(std::memory_order_acquire);
            /* Alleen met elkaar raken aan : anders was het een ongelukje (vallende steen of kist) en mag hij gewoon redden. */
            if (coop::pvp::g_FriendlyFire.load(std::memory_order_relaxed) && pvp != 0 && coop::clock::NowMs() - pvp < 3000) {
                why = "gedood door de partner zelf";
                return false;
            }
            if (PartnerLeft() > 0) {
                why = "de partner heeft net al iemand gered";
                return false;
            }
            return true;
        }

        HOOK_DEFINE_TRAMPOLINE(TryReviveHook) {
            static bool Callback(std::uintptr_t player) {
                g_LastReviveCallMs.store(coop::clock::NowMs());
#ifdef COOP_TEST_NO_FAIRY
                if (false) { /* testwereld heeft 999 feeen */
#else
                if (Orig(player)) {
#endif
                    Logging.Log("[botw-coop] redding : Link gered door het spel (fee of Mipha's Gratie)");
                    return true;
                }
                const int dist = PartnerDistance();
                const char* why = "";
                int life = -1, maxLife = -1;
                std::uintptr_t lifePtr = 0;
                if (!PartnerCanSave(why) || !coop::game::GetPlayerLife(life, maxLife, lifePtr) || lifePtr == 0) {
                    Logging.Log("[botw-coop] redding : geweigerd (%s, afstand %d m, leven van de partner %d kwart, zijn klok %d s) -> Game Over",
                        why, dist, coop::status::g_RemoteLife.load(), PartnerLeft());
                    return false;
                }
                const int restored = maxLife > 0 && maxLife < ReviveLife ? maxLife : ReviveLife;
                *reinterpret_cast<int*>(lifePtr) = restored;
                /* Zijn klok, niet de onze ; de relay bevestigt hem met RCLK. */
                Start(g_PartnerReadyMs, coop::config::g_ReviveDelayS);
                const int saver = coop::status::g_RemoteLifeFrom.load();
                s_Revives++;
                Logging.Log("[botw-coop] redding : Link gered door de partner (J%d op %d m), leven %d -> %d kwart (nr.%d)",
                    saver, dist, life, restored, s_Revives);
                char msg[64];
                std::snprintf(msg, sizeof(msg), Tr("Gered door %s!", "Saved by %s!"), coop::net_probe::Name(saver).c);
                coop::notify::Post(msg);
                g_SavedBy.store(saver, std::memory_order_relaxed);
                g_PendingSaved.store(dist < 0 ? 0 : dist);
                return true;
            }
        };
    }

    int OwnLeft() { return Left(g_OwnReadyMs); }
    int PartnerLeft() { return Left(g_PartnerReadyMs); }

    void OnClock(int id, int seconds) {
        if (seconds < 0 || seconds > 3600)
            return;
        const bool own = id == coop::session::g_LocalId;
        const int before = own ? OwnLeft() : PartnerLeft();
        Start(own ? g_OwnReadyMs : g_PartnerReadyMs, seconds);
        if (seconds != 0 || before != 0)
            Logging.Log("[botw-coop] redding : klok van %s (J%d) staat op %d s (relay)", own ? "ons" : "de partner", id, seconds);
    }

    void OnSaved() {
        /* Een relay met RCLK stuurde de klok al ; een oudere niet. */
        if (OwnLeft() == 0)
            Start(g_OwnReadyMs, coop::config::g_ReviveDelayS);
    }

    void OnPartnerGone() { g_PartnerReadyMs.store(0, std::memory_order_release); }

    void Install() {
        TryReviveHook::InstallAtOffset(TryRevive);
        Logging.Log("[botw-coop] redding : hook geplaatst op main+0x%lx", TryRevive);
    }

}
