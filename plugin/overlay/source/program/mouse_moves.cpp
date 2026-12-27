#include "mouse_moves.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "host_wait.hpp"
#include "minigame.hpp"
#include "mouse_input.hpp"
#include "mouse_rules.hpp"
#include "notify.hpp"
#include "seqvalue.hpp"
#include "warp.hpp"
#include "weapons.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

/* Zie mouse_moves.hpp. Nog niet in het spel gezien. */
namespace coop::mouse_moves {

    namespace {
        using namespace coop::anim_state;

        /* In het gewone spel, met Link vrij : geen menu, gesprek, filmpje, teleport of minigame. */
        bool Free() {
            return coop::game::IsWorldReady() && coop::game::PauseReasons() == 0 && !coop::cutscene::IsEventActive() && !coop::warp::IsBusy()
                && !coop::host_wait::Waiting() && !coop::minigame::Active();
        }

        /* ---- Bogen ---- */

        constexpr int MaxBag = 48, MostTicks = 10;
        constexpr std::uint64_t SwapMs = 3000, NameMs = 2000;

        struct Shown {
            char m_Name[64] = {};
            std::uint64_t m_Until = 0;
        };
        coop::SeqValue<Shown> s_Shown;

        struct Swap {
            char m_Name[48] = {};
            int m_Arrows = 0;
            bool m_Aiming = false;
            std::uint64_t m_Since = 0;   /* 0 : er wordt niet gewisseld */
        };

        bool CanSwap() {
            const auto base = Local(), shown = coop::anim_state::Shown();
            return Free() && !g_LocalAir.load(std::memory_order_relaxed) && (base == Ground || base == Guard || base == Sneak)
                && (shown == Ground || shown == Guard || shown == Sneak || shown == SneakAim || shown == Aim || shown == Lock || shown == Cold
                    || shown == Hot || shown == Hurt || shown == coop::anim_state::Whistle || shown == SneakWhistle);
        }

        int CountArrows(const coop::game::PouchEntry* bag, int n) {
            int arrows = 0;
            for (int i = 0; i < n; i++)
                if (bag[i].m_Type == 2 && bag[i].m_InInventory)
                    arrows += bag[i].m_Value;
            return arrows;
        }

        void Pick(int ticks, Swap& swap, std::uint64_t now) {
            static coop::game::PouchEntry s_Bag[MaxBag];
            const int n = coop::game::ReadPouch(s_Bag, MaxBag, 1u << 1 | 1u << 2);
            int bows[MaxBag], count = 0, worn = -1;
            for (int i = 0; i < n; i++)
                if (s_Bag[i].m_Type == 1 && s_Bag[i].m_InInventory) {
                    if (s_Bag[i].m_Equipped)
                        worn = count;
                    bows[count++] = i;
                }
            const int next = coop::mouse::NextBow(worn, count, ticks);
            if (count == 0 || next == worn)
                return;                                /* geen boog, of maar een */
            const auto& bow = s_Bag[bows[next]];
            const char* was = worn >= 0 ? s_Bag[bows[worn]].m_Name : "geen";
            if (!coop::game::EquipPouchItem(bow.m_Item)) {
                Logging.Log("[botw-coop] muis : boog %s pakken MISLUKT", bow.m_Name);
                return;
            }
            std::snprintf(swap.m_Name, sizeof(swap.m_Name), "%s", bow.m_Name);
            swap.m_Arrows = CountArrows(s_Bag, n);
            swap.m_Aiming = coop::anim_state::Shown() == Aim || coop::anim_state::Shown() == SneakAim;
            swap.m_Since = now;
            Shown shown;
            std::snprintf(shown.m_Name, sizeof(shown.m_Name), "%s", coop::notify::ItemName(bow.m_Name));
            shown.m_Until = now + NameMs;
            s_Shown.Store(shown);
            Logging.Log("[botw-coop] muis : boog %d van %d, %s -> %s (%d verder%s)", next + 1, count, was, bow.m_Name, ticks,
                swap.m_Aiming ? ", hij richt" : "");
        }

        /* De tas is meteen goed, maar Link krijgt de boog pas als het spel hem gemaakt heeft. */
        void Finish(Swap& swap, std::uint64_t now) {
            const bool made = coop::game::FinishEquip();
            coop::weapons::WornBow bows[2];
            const int seen = coop::weapons::BowsOnLink(bows);
            const bool held = made && seen == 1 && std::strcmp(bows[0].m_Name, swap.m_Name) == 0;
            if (!held && now - swap.m_Since < SwapMs)
                return;
            static coop::game::PouchEntry s_Bag[MaxBag];
            const int arrows = CountArrows(s_Bag, coop::game::ReadPouch(s_Bag, MaxBag, 1u << 2));
            const auto shown = coop::anim_state::Shown();
            Logging.Log("[botw-coop] muis : boog %s %s na %lu ms (bij Link %s), pijlen %d -> %d, richten %d -> %d", swap.m_Name,
                held ? "echt in handen" : "NIET in handen", now - swap.m_Since, seen > 0 ? bows[0].m_Name : "geen", swap.m_Arrows, arrows,
                swap.m_Aiming ? 1 : 0, shown == Aim || shown == SneakAim ? 1 : 0);
            swap.m_Since = 0;
        }

        void Bows(std::uint64_t now) {
            static Swap s_Swap;
            static int s_Ticks = 0;
            if (const int more = coop::mouse_input::TakeBowPlaces(); more != 0) {
                if (CanSwap()) {
                    s_Ticks += more;
                    s_Ticks = s_Ticks > MostTicks ? MostTicks : s_Ticks < -MostTicks ? -MostTicks : s_Ticks;
                } else {
                    static std::uint64_t s_Told = 0;
                    if (now - s_Told > 2000)
                        Logging.Log("[botw-coop] muis : nu geen andere boog (stand %d, getoond %d, los van de grond %d)", Local(), coop::anim_state::Shown(),
                            g_LocalAir.load(std::memory_order_relaxed) ? 1 : 0);
                    s_Told = now;
                }
            }
            if (s_Swap.m_Since != 0)
                Finish(s_Swap, now);
            if (s_Swap.m_Since != 0 || s_Ticks == 0)
                return;                                /* eerst de vorige afmaken, de tikken blijven staan */
            const int ticks = s_Ticks;
            s_Ticks = 0;
            if (CanSwap())
                Pick(ticks, s_Swap, now);
        }

        /* ---- Whistle sprinten ---- */

        constexpr std::uint64_t ButtonB = 1u << 1, ButtonZL = 1u << 8, CrossDown = 1u << 15;
        constexpr std::uint64_t FrameUs = 10000;       /* het spel leest een controller een paar keer per beeld */

#ifdef COOP_TEST_KIT
        std::atomic<bool> s_TestBows { false };
        std::atomic<int> s_Rhythm { 1 | 1 << 8 | 1 << 16 };
        coop::mouse::Rhythm Beat() {
            const int r = s_Rhythm.load(std::memory_order_relaxed);
            return { r & 0xff, r >> 8 & 0xff, (r >> 16) != 0 };
        }
#else
        constexpr coop::mouse::Rhythm Beat() { return {}; }
#endif

        coop::mouse::Footing Where(std::uint64_t buttons, int x, int y) {
            using coop::mouse::Footing;
            const float tilt = coop::mouse::Length(static_cast<float>(x) / 32767.0f, static_cast<float>(y) / 32767.0f);
            if (tilt < 0.4f || (buttons & (coop::mouse::CrossBars | coop::mouse::ButtonZR | ButtonZL)) != 0 || !Free())
                return Footing::No;
            const auto base = Local(), shown = coop::anim_state::Shown();
            if (base == Fall || (base == Ground && g_LocalAir.load(std::memory_order_relaxed)))
                return Footing::Brief;
            return base == Ground && (shown == Ground || shown == Lock || shown == coop::anim_state::Whistle || shown == Cold || shown == Hot || shown == Hurt
                || shown == Tired) ? Footing::Yes : Footing::No;
        }

        /* Wat het kostte : het laagste telt, want tussendoor komt er weer wat bij. */
        void Measure(bool active, std::uint64_t now) {
            static std::uint64_t s_Since = 0, s_Told = 0;
            static float s_From = 0.0f, s_Low = 0.0f, s_Way = 0.0f, s_X = 0.0f, s_Z = 0.0f;
            static int s_Frames = 0;
            if (!active && s_Since == 0)
                return;
            coop::game::Vitals v;
            coop::game::PlayerState st;
            const bool ok = coop::game::ReadVitals(v) && coop::game::ReadPlayer(st);
            if (active && ok && s_Since == 0) {
                const auto r = Beat();
                s_Since = s_Told = now;
                s_From = s_Low = v.m_Stamina;
                s_Way = 0.0f;
                s_Frames = 0;
                Logging.Log("[botw-coop] muis : whistle sprinten begint (B %d beelden in, %d los, fluiten %d), uithoudingsvermogen %.0f van %.0f", r.m_On, r.m_Off,
                    r.m_Whistle ? 1 : 0, static_cast<double>(v.m_Stamina), static_cast<double>(v.m_StaminaMax));
            } else if (ok) {
                s_Low = v.m_Stamina < s_Low ? v.m_Stamina : s_Low;
                s_Way += coop::mouse::Length(st.m_Pos[0] - s_X, st.m_Pos[2] - s_Z);
                s_Frames++;
            }
            if (ok) {
                s_X = st.m_Pos[0];
                s_Z = st.m_Pos[2];
            }
            const std::uint64_t ms = now - s_Since;
            if (s_Since == 0 || ms == 0 || (active && now - s_Told < 5000))
                return;
            s_Told = now;
            Logging.Log("[botw-coop] muis : whistle sprinten %s, %lu ms, %d beelden, uithoudingsvermogen %.0f -> %.0f (laagst %.0f), %.1f m, %.2f m/s",
                active ? "loopt" : "stopt", ms, s_Frames, static_cast<double>(s_From), static_cast<double>(ok ? v.m_Stamina : s_Low),
                static_cast<double>(s_Low), static_cast<double>(s_Way), static_cast<double>(s_Way * 1000.0f / static_cast<float>(ms)));
            if (!active)
                s_Since = 0;
        }
    }

    void OnFrame() {
        if (coop::config::g_MousePort.load(std::memory_order_relaxed) == 0)
            return;
#ifdef COOP_TEST_KIT
        if (Free() && s_TestBows.exchange(false, std::memory_order_relaxed)) {
            int before = 0, after = 0;
            coop::game::AddInventoryItem("NormalArrow", 20, before, after);
            /* Een volle tas : eerst drie bogen van dezelfde soort weg, anders is niet te zien of er echt een andere komt. */
            if (coop::game::CannotGetItem("Weapon_Bow_001", 1))
                for (int i = 0; i < 3; i++)
                    coop::game::RemoveInventoryItem("Weapon_Bow_032", 0, before, after);
            for (const char* name : { "Weapon_Bow_001", "Weapon_Bow_009", "Weapon_Bow_033" })
                if (!coop::game::CannotGetItem(name, 1)) {
                    coop::game::AddInventoryItem(name, 2000, before, after);
                    Logging.Log("[botw-coop] muis : test, %s in de tas (%d -> %d)", name, before, after);
                }
        }
#endif
        Bows(coop::clock::NowMs());
    }

    Press Whistle(std::uint64_t buttons, int stickX, int stickY) {
        static coop::mouse::WhistleRun s_Run;
        static coop::mouse::WhistleRun::Out s_Out;
        static std::uint64_t s_LastUs = 0;
        if (coop::config::g_MousePort.load(std::memory_order_relaxed) == 0)
            return {};
        const bool held = coop::mouse_input::WhistleHeld();
        if (const std::uint64_t nowUs = coop::clock::NowUs(); nowUs - s_LastUs >= FrameUs || (!held && s_Out.m_Active)) {
            s_LastUs = nowUs;
            s_Out = s_Run.Step(held, held ? Where(buttons, stickX, stickY) : coop::mouse::Footing::No, Beat());
            Measure(s_Out.m_Active, nowUs / 1000);
        }
        if (!s_Out.m_Active)
            return {};
        return { true, ButtonB | CrossDown, (s_Out.m_B ? ButtonB : 0) | (s_Out.m_Whistle ? CrossDown : 0) };
    }

    bool BowText(char* out, std::size_t cap) {
        Shown shown;
        if (!s_Shown.TryLoad(shown) || coop::clock::NowMs() >= shown.m_Until)
            return false;
        coop::ClipText(out, cap, shown.m_Name, 24);
        return true;
    }

#ifdef COOP_TEST_KIT
    void AskTestBows() { s_TestBows.store(true, std::memory_order_relaxed); }
    void SetRhythm(const coop::mouse::Rhythm& r) {
        s_Rhythm.store(r.m_On | r.m_Off << 8 | (r.m_Whistle ? 1 << 16 : 0), std::memory_order_relaxed);
        Logging.Log("[botw-coop] muis : ritme B %d beelden in, %d los, fluiten %d", r.m_On, r.m_Off, r.m_Whistle ? 1 : 0);
    }
#endif

}
