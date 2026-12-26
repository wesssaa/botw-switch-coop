#include "sky_sync.hpp"

#include "game.hpp"
#include "minigame_guard.hpp"
#include "minigame_sky.hpp"
#include "saves.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

namespace coop::sky_sync {

    namespace {
        constexpr std::uint64_t FixedFrames = 10; /* een vraag van het spel blijft 4 beelden staan en komt elk beeld terug */

        std::atomic<std::uint64_t> s_Frames { FixedFrames };
        std::atomic<std::uint64_t> s_FixedAt { 0 };  /* laatste keer dat het spel zelf om weer vroeg */
        std::atomic<bool>          s_Asked { false }; /* het verzoek dat nu loopt is van ons */
        Table s_Known;   /* laatst gemeld of overgenomen */
        Table s_Pending; /* van de relay, voor een dag die hier nog komt */
        int   s_Following = -1;

        /* ksys::world::Manager::setWeatherType : hierlangs vraagt het spel om vast weer. Ons eigen verzoek schrijft de velden
           rechtstreeks. Sommige vragers wijken voor een zwaardere weersoort : ons verzoek moet dus eerst weg. */
        constexpr std::uintptr_t SetWeatherType = 0x14315dc;
        HOOK_DEFINE_TRAMPOLINE(SetWeatherHook) {
            static void Callback(void* mgr, std::uint32_t type, bool now, bool yield, bool demo) {
                if (type <= static_cast<std::uint32_t>(coop::sky_rules::LastType)) {
                    s_FixedAt.store(s_Frames.load(std::memory_order_relaxed), std::memory_order_relaxed);
                    if (s_Asked.exchange(false, std::memory_order_relaxed))
                        coop::game::DropWeatherRequest();
                }
                if (coop::minigame_sky::On() && !demo)
                    type = 0;
                Orig(mgr, type, now, yield, demo);
            }
        };

        void Follow(const coop::game::WorldState& world, int own, bool outside) {
            static coop::sky_rules::Follower s_Follower;
            const int wanted = g_Near.load(std::memory_order_acquire);
            const bool fixed = s_Frames.load(std::memory_order_relaxed) - s_FixedAt.load(std::memory_order_relaxed) < FixedFrames;
            const bool asked = s_Follower.Step(wanted, world.m_Weather, own, outside && !fixed) && coop::game::RequestWeather(wanted);
            s_Asked.store(asked, std::memory_order_relaxed);
            const int following = asked ? wanted : -1;
            if (following == s_Following)
                return;
            s_Following = following;
            if (asked)
                Logging.Log("[botw-coop] weer : wij volgen de speler dichtbij, weer %d (hier %d, klimaat %d)", wanted, world.m_Weather, world.m_Climate);
            else
                Logging.Log("[botw-coop] weer : weer ons eigen weer (%s)", fixed ? "vast weer van het spel" : !outside ? "niet buiten" : wanted < 0 ? "niemand dichtbij" : "al gelijk");
        }

        int TypeNow(const coop::game::WorldState& world, const Table& table) {
            if (world.m_Climate < 0 || world.m_Climate >= coop::sky_rules::Climates)
                return -1;
            return table.m_Types[world.m_Climate * coop::sky_rules::Days * coop::sky_rules::Slots + coop::sky_rules::SlotOf(world.m_Time)];
        }
    }

    void Install() {
        SetWeatherHook::InstallAtOffset(SetWeatherType);
        Logging.Log("[botw-coop] weer : hook geplaatst op main+0x%lx", SetWeatherType);
    }

    void OnFrame() {
        s_Frames.fetch_add(1, std::memory_order_relaxed);
        /* Minigame : hier altijd helder (minigame_sky). Wat de server intussen stuurt, wacht in g_Orders. */
        if (coop::minigame_guard::Isolated()) {
            s_Asked.store(false, std::memory_order_relaxed);
            s_Following = -1;
            return;
        }
        if (!g_Cap.load(std::memory_order_acquire)) {
            s_Known.m_Day = s_Pending.m_Day = -1; /* na opnieuw verbinden alles nog eens melden */
            s_Asked.store(false, std::memory_order_relaxed);
            s_Following = -1;
            return;
        }
        for (Table order; g_Orders.Pop(order);)
            s_Pending = order;

        coop::game::WorldState world;
        coop::game::SkyState sky;
        if (!coop::game::IsWorldReady() || !coop::game::ReadWorld(world) || !coop::game::ReadSky(world, sky)) {
            s_Asked.store(false, std::memory_order_relaxed);
            return;
        }
        /* Nieuwe dag, maar de tabel is nog niet opgeschoven : wachten. */
        if (sky.m_WeekDay == world.m_NumberOfDays % 7) {
            if (s_Pending.m_Day == sky.m_Table.m_Day && !sky.m_Table.Same(s_Pending)) {
                if (coop::saves::SaveBusy())
                    return;
                Logging.Log("[botw-coop] weer : tabel van de sessie overgenomen voor dag %d (klimaat %d, nu %d -> %d)", s_Pending.m_Day,
                    world.m_Climate, TypeNow(world, sky.m_Table), TypeNow(world, s_Pending));
                coop::game::WriteSky(world, s_Pending);
                sky.m_Table = s_Pending;
                s_Known = s_Pending;
            }
            if (s_Pending.m_Day == sky.m_Table.m_Day) {
                s_Known = s_Pending; /* de relay kent hem al */
                s_Pending.m_Day = -1;
            }
            if (!s_Known.Same(sky.m_Table) && g_Reports.Push(sky.m_Table))
                s_Known = sky.m_Table;
            coop::game::SetSunShower(world, TypeNow(world, sky.m_Table) == 0 && coop::sky_rules::SunShower(world.m_NumberOfDays, world.m_Time));
        }
        Follow(world, TypeNow(world, sky.m_Table), sky.m_OpenWorld);
    }

}
