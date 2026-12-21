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

        std::uint64_t s_LastReviveMs = 0;
        int s_Revives = 0;

        /* Partenaire present : connecte, en jeu (positions recues), vivant, assez pres. */
        bool PartnerCanSave(int& dist, const char*& why) {
            dist = -1;
            if (!coop::config::g_Revive) {
                why = "instelling revive=0";
                return false;
            }
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            if (!coop::session::g_Remote.Snapshot(prev, last, updates)) {
                why = "geen partner in het spel";
                return false;
            }
            if (coop::status::g_RemoteLife.load() <= 0) {
                why = "leven van de partner onbekend of partner dood";
                return false;
            }
            coop::game::PlayerState st;
            if (!coop::game::ReadPlayer(st)) {
                why = "eigen positie onleesbaar";
                return false;
            }
            const float dx = last.m_Mtx[3] - st.m_Pos[0], dy = last.m_Mtx[7] - st.m_Pos[1], dz = last.m_Mtx[11] - st.m_Pos[2];
            dist = static_cast<int>(std::sqrt(dx * dx + dy * dy + dz * dz));
            if (dist > coop::config::g_ReviveRangeM) {
                why = "partner te ver weg";
                return false;
            }
            const std::uint64_t now = coop::clock::NowMs();
            const std::uint64_t pvp = coop::pvp::g_LastHitMs.load(std::memory_order_acquire);
            if (pvp != 0 && now - pvp < 3000) {
                why = "gedood door de partner zelf";
                return false;
            }
            if (s_LastReviveMs != 0 && now - s_LastReviveMs < static_cast<std::uint64_t>(coop::config::g_ReviveDelayS) * 1000) {
                why = "vorige redding te kort geleden";
                return false;
            }
            return true;
        }

        HOOK_DEFINE_TRAMPOLINE(TryReviveHook) {
            static bool Callback(std::uintptr_t player) {
                g_LastReviveCallMs.store(coop::clock::NowMs());
                if (Orig(player)) {
                    Logging.Log("[botw-coop] redding : Link gered door het spel (fee of Mipha's Gratie)");
                    return true;
                }
                int dist = -1;
                const char* why = "";
                int life = -1, maxLife = -1;
                std::uintptr_t lifePtr = 0;
                if (!PartnerCanSave(dist, why) || !coop::game::GetPlayerLife(life, maxLife, lifePtr) || lifePtr == 0) {
                    Logging.Log("[botw-coop] redding : geweigerd (%s, afstand %d m, leven van de partner %d kwart, -1 onbekend) -> Game Over",
                        why, dist, coop::status::g_RemoteLife.load());
                    return false;
                }
                const int restored = maxLife > 0 && maxLife < ReviveLife ? maxLife : ReviveLife;
                *reinterpret_cast<int*>(lifePtr) = restored;
                s_LastReviveMs = coop::clock::NowMs();
                s_Revives++;
                Logging.Log("[botw-coop] redding : Link gered door de partner (J%d op %d m), leven %d -> %d kwart (nr.%d)",
                    coop::session::g_Remote.Id(), dist, life, restored, s_Revives);
                char msg[64];
                std::snprintf(msg, sizeof(msg), Tr("Gered door %s! (weer over %d s)", "Saved by %s! (cooldown %d s)"), coop::net_probe::Name(coop::session::g_Remote.Id()).c,
                    coop::config::g_ReviveDelayS);
                coop::notify::Post(msg);
                g_PendingSaved.store(dist < 0 ? 0 : dist);
                return true;
            }
        };
    }

    void Install() {
        TryReviveHook::InstallAtOffset(TryRevive);
        Logging.Log("[botw-coop] redding : hook geplaatst op main+0x%lx", TryRevive);
    }

}
