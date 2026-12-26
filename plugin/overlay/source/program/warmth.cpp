#include "warmth.hpp"

#include "flame_rules.hpp"
#include "game.hpp"
#include "log_budget.hpp"
#include "pops.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>

/* Zie warmth.hpp. */
namespace coop::warmth {

    namespace {
        /* Gevoelde temperatuur van een chemische vorm (1.9.0) : +0x170 voor Link, anders +0x174. */
        constexpr std::uintptr_t FeltTemperature = 0x10f2cf0;

        std::atomic<std::uintptr_t> s_Body { 0 };     /* chemische vorm van onze Link, 0 : geen vlam in de buurt */
        std::atomic<float>          s_Distance { 0.0f };
        coop::log_budget::Budget    s_Logs { 10 };

        HOOK_DEFINE_TRAMPOLINE(FeltTemperatureHook) {
            static float Callback(std::uintptr_t body) {
                const float felt = Orig(body);
                if (g_Comfort.load(std::memory_order_relaxed) && body != 0 && body == s_Body.load(std::memory_order_relaxed))
                    return 20.0f;
                return body != 0 && body == s_Body.load(std::memory_order_relaxed)
                    ? coop::flame_rules::WarmedBy(felt, s_Distance.load(std::memory_order_relaxed)) : felt;
            }
        };
    }

    void Install() { FeltTemperatureHook::InstallAtOffset(FeltTemperature); }

    void OnFrame() {
        coop::game::PlayerState st;
        std::uintptr_t body = 0;
        if (coop::game::IsWorldReady() && coop::game::ReadPlayer(st) && st.m_PlayerActor != 0) {
            const float chest[3] = { st.m_Pos[0], st.m_Pos[1] + 1.0f, st.m_Pos[2] };
            const float distance = coop::pops::FlameDistance(chest);
            if (distance < coop::flame_rules::WarmReach || g_Comfort.load(std::memory_order_relaxed)) {
                body = coop::game::GetActorChemical(st.m_PlayerActor);
                s_Distance.store(distance, std::memory_order_relaxed);
            }
        }
        const bool was = s_Body.exchange(body, std::memory_order_relaxed) != 0;
        if (was != (body != 0) && s_Logs.Allow()) {
            const float felt = body != 0 ? FeltTemperatureHook::Orig(body) : 0.0f;
            if (body != 0)
                Logging.Log("[botw-coop] warmte : vlam van de partner op %.1f m, %.0f graden wordt %.0f",
                    static_cast<double>(s_Distance.load(std::memory_order_relaxed)), static_cast<double>(felt),
                    static_cast<double>(coop::flame_rules::WarmedBy(felt, s_Distance.load(std::memory_order_relaxed))));
            else
                Logging.Log("[botw-coop] warmte : vlam van de partner weg");
        }
    }

}
