#include "horse_roll.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "horse_seed.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>
#include <cstdint>

/* Zie horse_roll.hpp. Het spel heeft wat wij nodig hebben op deze drie plekken nog in x19 (het punt of het paard) en w26 staan. */
extern "C" {
    [[gnu::visibility("hidden")]] std::uint32_t coop_horse_count(void* random);
    [[gnu::visibility("hidden")]] std::uint32_t coop_horse_kind(void* random);
    [[gnu::visibility("hidden")]] bool coop_horse_seed(void* params, const std::int32_t** out, const void* name);
    [[gnu::visibility("hidden"), gnu::used]] std::uint32_t coop_horse_count_c(void* random, std::uintptr_t action);
    [[gnu::visibility("hidden"), gnu::used]] std::uint32_t coop_horse_kind_c(void* random, std::uintptr_t action, std::uint32_t index);
    [[gnu::visibility("hidden"), gnu::used]] bool coop_horse_seed_c(void* params, const std::int32_t** out, const void* name, std::uintptr_t horse);
}
asm(R"(
    .pushsection .text.coop_horse_roll, "ax", %progbits
    .align 2
    .global coop_horse_count
    .hidden coop_horse_count
    .type coop_horse_count, %function
coop_horse_count:
    mov x1, x19
    b coop_horse_count_c
    .global coop_horse_kind
    .hidden coop_horse_kind
    .type coop_horse_kind, %function
coop_horse_kind:
    mov x1, x19
    mov w2, w26
    b coop_horse_kind_c
    .global coop_horse_seed
    .hidden coop_horse_seed
    .type coop_horse_seed, %function
coop_horse_seed:
    mov x3, x19
    b coop_horse_seed_c
    .popsection
)");

namespace coop::horse_roll {

    namespace {
        namespace seed = coop::horse_seed;

        constexpr std::uintptr_t Random = 0xeb6e7c, GetIntParam = 0x10c9bb8;
        constexpr std::uint32_t BranchLink(std::int64_t distance) { return 0x94000000u | (static_cast<std::uint32_t>(distance >> 2) & 0x3ffffffu); }

        constexpr std::uint64_t FreshMs = 15000;    /* zo lang geldt de laatst gehoorde dag */

        std::uintptr_t s_Base = 0;
        std::atomic<std::uint32_t> s_Period { 0 };
        std::atomic<unsigned> s_Counts { 0 }, s_Kinds { 0 }, s_Seeds { 0 }, s_NoPlace { 0 };

        std::uint64_t s_Updates = 0, s_UpdateMs = 0;
        unsigned s_Logged = 0;
        std::uint64_t s_LogMs = 0;

        /* Plek uit de matrix van de acteur (+0x398, 3x4 per rij). */
        bool PlaceOf(std::uintptr_t actor, float& x, float& z) {
            if (actor == 0) {
                s_NoPlace.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            x = *reinterpret_cast<const float*>(actor + 0x3a4);
            z = *reinterpret_cast<const float*>(actor + 0x3c4);
            if (seed::Known(x, z))
                return true;
            s_NoPlace.fetch_add(1, std::memory_order_relaxed);
            return false;
        }

        std::uint32_t Roll(void* random) { return reinterpret_cast<std::uint32_t (*)(void*)>(s_Base + Random)(random); }

        std::uintptr_t ActorOf(std::uintptr_t action) { return *reinterpret_cast<const std::uintptr_t*>(action + 8); }
    }

    std::uint32_t Count(void* random, std::uintptr_t action) {
        float x = 0.0f, z = 0.0f;
        if (!PlaceOf(ActorOf(action), x, z))
            return Roll(random);
        s_Counts.fetch_add(1, std::memory_order_relaxed);
        return seed::Count(x, z);
    }

    std::uint32_t Kind(void* random, std::uintptr_t action, std::uint32_t index) {
        float x = 0.0f, z = 0.0f;
        if (!PlaceOf(ActorOf(action), x, z))
            return Roll(random);
        s_Kinds.fetch_add(1, std::memory_order_relaxed);
        return seed::KindOf(x, z, s_Period.load(std::memory_order_relaxed), index);
    }

    bool Seed(void* params, const std::int32_t** out, const void* name, std::uintptr_t horse) {
        if (reinterpret_cast<bool (*)(void*, const std::int32_t**, const void*)>(s_Base + GetIntParam)(params, out, name))
            return true;
        float x = 0.0f, z = 0.0f;
        if (!PlaceOf(horse, x, z))
            return false;
        /* Het spel leest het getal meteen hierna, op de thread die dit paard maakt ; er zijn er nooit zoveel tegelijk. */
        static std::int32_t s_Values[32];
        static std::atomic<unsigned> s_Next { 0 };
        std::int32_t& value = s_Values[s_Next.fetch_add(1, std::memory_order_relaxed) % 32];
        value = static_cast<std::int32_t>(seed::LookOf(x, z, s_Period.load(std::memory_order_relaxed)));
        *out = &value;
        s_Seeds.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    void Install() {
        if (!coop::config::g_HorseLooks)
            return;
        s_Base = exl::util::GetMainModuleInfo().m_Total.m_Start;
        const struct {
            std::uintptr_t m_Site, m_Was, m_To;
        } calls[] = {
            { 0x787d58, Random, reinterpret_cast<std::uintptr_t>(&coop_horse_count) },
            { 0x788608, Random, reinterpret_cast<std::uintptr_t>(&coop_horse_kind) },
            { 0x11a58f8, GetIntParam, reinterpret_cast<std::uintptr_t>(&coop_horse_seed) },
        };
        /* Alles of niets : een half aangepast groepje zegt bij een proef niets. */
        for (const auto& c : calls) {
            const auto distance = static_cast<std::int64_t>(c.m_To) - static_cast<std::int64_t>(s_Base + c.m_Site);
            if (*reinterpret_cast<const std::uint32_t*>(s_Base + c.m_Site) != BranchLink(static_cast<std::int64_t>(c.m_Was) - static_cast<std::int64_t>(c.m_Site))
                || distance >= 0x8000000 || distance < -0x8000000) {
                Logging.Log("[botw-coop] paarden gelijk : aanroep %lx niet verlegd (afstand %ld), kleur en soort blijven per speler", c.m_Site,
                    static_cast<long>(distance));
                return;
            }
        }
        for (const auto& c : calls) {
            exl::patch::CodePatcher patcher(c.m_Site);
            patcher.Write<std::uint32_t>(BranchLink(static_cast<std::int64_t>(c.m_To) - static_cast<std::int64_t>(s_Base + c.m_Site)));
        }
        Logging.Log("[botw-coop] paarden gelijk : aanroepen verlegd");
    }

    void OnFrame() {
        if (!coop::config::g_HorseLooks)
            return;
        const std::uint64_t now = coop::clock::NowMs();
        const auto& remote = coop::session::g_RemoteWorld;
        if (const auto updates = remote.m_Updates.load(std::memory_order_acquire); updates != s_Updates) {
            s_Updates = updates;
            s_UpdateMs = now;
        }
        coop::game::WorldState world;
        if (!coop::game::ReadWorld(world))
            return;
        const int day = seed::SessionDay(world.m_NumberOfDays, remote.m_NumberOfDays.load(std::memory_order_acquire), s_Updates != 0 && now - s_UpdateMs < FreshMs);
        s_Period.store(seed::Period(day), std::memory_order_relaxed);
        if (const unsigned made = s_Counts.load(std::memory_order_relaxed) + s_Kinds.load(std::memory_order_relaxed) + s_Seeds.load(std::memory_order_relaxed) + s_NoPlace.load(std::memory_order_relaxed);
            made != s_Logged && now - s_LogMs > 5000) {
            s_Logged = made;
            s_LogMs = now;
            static int s_Logs = 0;
            if (s_Logs++ < 100)
                Logging.Log("[botw-coop] paarden gelijk : dag %d, week %u ; tot nu toe %u keer aantal, %u keer soort, %u keer manen en vacht, %u keer zonder plek (dan kiest het spel)", day,
                    seed::Period(day), s_Counts.load(std::memory_order_relaxed), s_Kinds.load(std::memory_order_relaxed), s_Seeds.load(std::memory_order_relaxed),
                    s_NoPlace.load(std::memory_order_relaxed));
        }
    }

}

std::uint32_t coop_horse_count_c(void* random, std::uintptr_t action) { return coop::horse_roll::Count(random, action); }
std::uint32_t coop_horse_kind_c(void* random, std::uintptr_t action, std::uint32_t index) { return coop::horse_roll::Kind(random, action, index); }
bool coop_horse_seed_c(void* params, const std::int32_t** out, const void* name, std::uintptr_t horse) {
    return coop::horse_roll::Seed(params, out, name, horse);
}
