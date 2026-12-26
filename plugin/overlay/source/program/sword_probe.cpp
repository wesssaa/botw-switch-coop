#include "sword_probe.hpp"

#ifdef COOP_TEST_KIT

#include "anim_state.hpp"
#include "clock.hpp"
#include "game.hpp"
#include "model_calc.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

/* Zie sword_probe.hpp. */
namespace coop::sword_probe {

    namespace {
        constexpr std::uint64_t ReportMs = 10000;
        constexpr unsigned long EnoughFrames = 1200;
        constexpr float Small = 0.005f; /* m : zo dicht erop is gelijk */

        /* Een beurt van de pop of van zijn wapen in dit beeld. m_Begin en m_End : volgnummer over alle acteurs. */
        struct Turn {
            std::atomic<std::uintptr_t> m_Actor { 0 };
            std::atomic<std::uint32_t> m_Calls { 0 }, m_Begin { 0 }, m_End { 0 };
            std::atomic<std::uintptr_t> m_Thread { 0 };
        };
        Turn s_Pop, s_Weapon;
        std::atomic<std::uint32_t> s_Order { 1 };
        std::atomic<int> s_Busy { 0 }, s_MostBusy { 0 };
        coop::game::Bone s_Bone;
        float s_HandAfter[12];              /* hand direct na het doorrekenen van de pop */
        std::atomic<bool> s_HandRead { false };

        std::uintptr_t Thread() {
            std::uintptr_t id;
            __asm__("mrs %0, tpidrro_el0" : "=r"(id));
            return id;
        }

        void Calc(std::uintptr_t actor, coop::model_calc::RunFn run) {
            Turn* const turn = actor == 0 ? nullptr : actor == s_Pop.m_Actor.load(std::memory_order_relaxed) ? &s_Pop
                : actor == s_Weapon.m_Actor.load(std::memory_order_relaxed) ? &s_Weapon : nullptr;
            const int busy = s_Busy.fetch_add(1, std::memory_order_acq_rel) + 1;
            for (int most = s_MostBusy.load(std::memory_order_relaxed); busy > most && !s_MostBusy.compare_exchange_weak(most, busy);) { }
            const auto begin = turn != nullptr ? s_Order.fetch_add(1, std::memory_order_acq_rel) : 0;
            run(actor);
            if (turn != nullptr) {
                if (turn == &s_Pop)
                    s_HandRead.store(coop::game::ReadBone(actor, "Weapon_R", s_Bone, s_HandAfter), std::memory_order_release);
                turn->m_Begin.store(begin, std::memory_order_relaxed);
                turn->m_Thread.store(Thread(), std::memory_order_relaxed);
                turn->m_End.store(s_Order.fetch_add(1, std::memory_order_acq_rel), std::memory_order_relaxed);
                turn->m_Calls.fetch_add(1, std::memory_order_release);
            }
            s_Busy.fetch_sub(1, std::memory_order_acq_rel);
        }

        void Compose(const float* a, const float* b, float* out) {
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++)
                    out[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + (c == 3 ? a[r * 4 + 3] : 0.0f);
        }
        float Apart(const float* a, const float* b) {
            const float x = a[3] - b[3], y = a[7] - b[7], z = a[11] - b[11];
            return std::sqrt(x * x + y * y + z * z);
        }
        /* Hoek tussen twee standen in graden. */
        float Turned(const float* a, const float* b) {
            float trace = 0.0f;
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++)
                    trace += a[r * 4 + c] * b[r * 4 + c];
            const float cosine = (trace - 1.0f) * 0.5f;
            return std::acos(cosine > 1.0f ? 1.0f : cosine < -1.0f ? -1.0f : cosine) * 57.29578f;
        }

        struct Row {
            char m_Name[40];
            float m_Lag, m_Turn;
            unsigned m_Ms;                  /* beeldtijd bij de grootste achterstand */
            bool m_New;
        };
        Row s_Rows[24] = {};

        void NoteRow(const char* name, float lag, float turn, unsigned ms) {
            if (name == nullptr || *name == '\0')
                return;
            for (Row& r : s_Rows) {
                if (r.m_Name[0] == '\0')
                    std::snprintf(r.m_Name, sizeof(r.m_Name), "%s", name);
                if (std::strncmp(r.m_Name, name, sizeof(r.m_Name) - 1) != 0)
                    continue;
                if (lag > r.m_Lag) {
                    r.m_Lag = lag;
                    r.m_Turn = turn;
                    r.m_Ms = ms;
                    r.m_New = lag > 0.05f;
                }
                return;
            }
        }

        /* Alles sinds het begin ; de vorige stand om mee te vergelijken. */
        unsigned long s_Frames = 0, s_After = 0, s_Before = 0, s_Same = 0, s_Missing = 0, s_OtherThread = 0, s_Rests = 0, s_Busy0 = 0;
        float s_LagSum = 0.0f, s_LagMax = 0.0f, s_RestMax = 0.0f, s_RestTurn = 0.0f;
        std::uint64_t s_LastMs = 0, s_ReportMs = 0;
        float s_LastPuppet[12], s_LastWorld[12];
        char s_LastName[40] = "";
        bool s_Installed = false;

        void Report() {
            for (Row& r : s_Rows)
                if (r.m_New) {
                    r.m_New = false;
                    Logging.Log("[botw-coop] zwaardproef : in \"%s\" liep het wapen hoogstens %.1f cm en %.0f graden achter (beeldtijd %u ms)", r.m_Name,
                        static_cast<double>(r.m_Lag * 100.0f), static_cast<double>(r.m_Turn), r.m_Ms);
                }
            const unsigned long turns = s_After + s_Before + s_Same;
            const char* const verdict = !s_Installed ? "geen oordeel : aanroep niet verlegd"
                : turns < EnoughFrames ? "nog te kort, blijf bewegen"
                : s_Same != 0 || s_OtherThread != 0 || (s_After != 0 && s_Before != 0) ? "A KAN NIET : de volgorde wisselt of het loopt naast elkaar"
                : s_Rests == 0 || s_RestMax > Small ? "A HELPT NIET GENOEG : de hand verandert daarna nog"
                : s_Before == 0 ? "A KAN : alleen de plek van het wapen schrijven" : "A KAN, maar het wapen moet dan nog een keer doorgerekend worden";
            Logging.Log("[botw-coop] zwaardproef : %lu beelden, achterstand gemiddeld %.1f en hoogstens %.1f cm ; met A nog hoogstens %.1f cm en %.0f graden",
                s_Frames, static_cast<double>(s_LagSum / static_cast<float>(s_Frames) * 100.0f), static_cast<double>(s_LagMax * 100.0f),
                static_cast<double>(s_RestMax * 100.0f), static_cast<double>(s_RestTurn));
            Logging.Log("[botw-coop] zwaardproef : wapen na de pop %lu, ervoor %lu, tegelijk %lu, een van beide niet of dubbel %lu ; andere thread %lu ; hoogstens %d acteurs tegelijk, %lu keer bezig bij het begin",
                s_After, s_Before, s_Same, s_Missing, s_OtherThread, s_MostBusy.load(std::memory_order_relaxed), s_Busy0);
            Logging.Log("[botw-coop] zwaardproef : oordeel : %s", verdict);
        }
    }

    void Install() {
        s_Installed = coop::model_calc::Installed();
        coop::model_calc::g_Watch = Calc;
        Logging.Log("[botw-coop] zwaardproef : %s", s_Installed ? "klaar om te meten" : "aanroep niet verlegd, alleen de achterstand wordt gemeten");
    }

    void OnFrame(unsigned long puppet, const float* puppetMtx, unsigned long weapon, const float* hand, const float* world) {
        const std::uint64_t now = coop::clock::NowMs();
        const unsigned ms = static_cast<unsigned>(now - s_LastMs);
        const bool follows = s_LastMs != 0 && ms < 500 && s_Pop.m_Actor.load(std::memory_order_relaxed) == puppet
            && s_Weapon.m_Actor.load(std::memory_order_relaxed) == weapon;
        const auto popCalls = s_Pop.m_Calls.exchange(0, std::memory_order_acquire), weaponCalls = s_Weapon.m_Calls.exchange(0, std::memory_order_acquire);
        const bool read = s_HandRead.exchange(false, std::memory_order_acquire);
        if (follows) {
            /* De hand van nu is die van het vorige beeld : daar had het wapen toen moeten zijn. */
            float should[12];
            Compose(s_LastPuppet, hand, should);
            const float lag = Apart(should, s_LastWorld);
            s_Frames++;
            s_LagSum += lag;
            s_LagMax = lag > s_LagMax ? lag : s_LagMax;
            NoteRow(s_LastName, lag, Turned(should, s_LastWorld), ms);
            s_Busy0 += s_Busy.load(std::memory_order_relaxed) != 0;
            if (popCalls != 1 || weaponCalls != 1)
                s_Missing++;
            else {
                const auto popBegin = s_Pop.m_Begin.load(std::memory_order_relaxed), popEnd = s_Pop.m_End.load(std::memory_order_relaxed);
                const auto begin = s_Weapon.m_Begin.load(std::memory_order_relaxed), end = s_Weapon.m_End.load(std::memory_order_relaxed);
                (begin > popEnd ? s_After : end < popBegin ? s_Before : s_Same)++;
                s_OtherThread += s_Pop.m_Thread.load(std::memory_order_relaxed) != s_Weapon.m_Thread.load(std::memory_order_relaxed);
                if (read) {
                    s_Rests++;
                    const float rest = Apart(s_HandAfter, hand), turn = Turned(s_HandAfter, hand);
                    s_RestMax = rest > s_RestMax ? rest : s_RestMax;
                    s_RestTurn = turn > s_RestTurn ? turn : s_RestTurn;
                }
            }
            if (now - s_ReportMs > ReportMs) {
                s_ReportMs = now;
                Report();
            }
        }
        s_LastMs = now;
        std::memcpy(s_LastPuppet, puppetMtx, sizeof(s_LastPuppet));
        std::memcpy(s_LastWorld, world, sizeof(s_LastWorld));
        const char* const name = coop::anim_state::RunningOn(puppet);
        std::snprintf(s_LastName, sizeof(s_LastName), "%s", name != nullptr ? name : "");
        s_Pop.m_Actor.store(puppet, std::memory_order_relaxed);
        s_Weapon.m_Actor.store(weapon, std::memory_order_relaxed);
    }

}

#endif
