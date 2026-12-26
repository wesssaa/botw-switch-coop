#include "minigame_lock.hpp"

#include "clock.hpp"
#include "flags.hpp"
#include "game.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>

/* Zie minigame_lock.hpp. Nog niet in het spel gezien. */
namespace coop::minigame_lock {

    namespace {
        /* 1.9.0. Kan deze rune nu ? (beheerder, rune, Link) ; elke start van een rune gaat hierlangs, van bom tot motor en amiibo, en het
           snelmenu ook. En : mag Link het zweefdoek openen ? (main+0xc751b0 en +0xcb1c90, meer niet). Niet de vraag of hij er een heeft
           (0xd37080) : zonder doek zet main+0xca99fc hem elk beeld terug op het Plateau zodra hij daar buiten is (26-12-2026). */
        constexpr std::uintptr_t RuneUsable = 0xb33e18, CanGlide = 0xcd917c;

        /* De vier krachten lezen de eerste (main+0xcd93b8, +0xcd9450, +0xcd94cc, +0xcd9520), de tas de volgende drie, de kaart de vijfde. */
        constexpr const char* Names[] = { "HeroSoulProhibition", "EatProhibition", "UseProhibition", "CarryProhibition", "WarpProhibition",
            "NakedIsland_ProhibitAmiibo" };
        constexpr int Count = static_cast<int>(sizeof(Names) / sizeof(Names[0]));

        std::atomic<bool> s_On { false }, s_Glider { true }, s_OpenPad { false };
        std::atomic<int> s_Runes { 0 }, s_Gliders { 0 };     /* zo vaak nee gezegd, voor het logboek */
        bool s_Mine[Count] = {};                             /* door ons gezet : alleen die gaan er straks weer af */
        std::uint64_t s_Next = 0;

        HOOK_DEFINE_TRAMPOLINE(RuneUsableHook) {
            static bool Callback(std::uintptr_t manager, int rune, std::uintptr_t player) {
                if (!s_On.load(std::memory_order_acquire))
                    return Orig(manager, rune, player);
                s_Runes.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        };
        HOOK_DEFINE_TRAMPOLINE(CanGlideHook) {
            static bool Callback() {
                if (!s_On.load(std::memory_order_acquire) || s_Glider.load(std::memory_order_relaxed))
                    return Orig();
                s_Gliders.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        };

        /* true : alles staat zoals het moet. */
        bool Forbid(bool on) {
            bool all = true;
            for (int i = 0; i < Count; i++) {
                const std::uint32_t hash = coop::flags::Crc32(Names[i]);
                const int now = coop::flags::Query(hash);
                if (now < 0)
                    all = false;
                else if (on ? (now & 1) == 0 : s_Mine[i] && (now & 1) != 0) {
                    const bool set = coop::flags::SetLocalState(hash, on);
                    all &= set;
                    s_Mine[i] = on ? s_Mine[i] || set : !set;
                } else if (!on)
                    s_Mine[i] = false;
            }
            return all;
        }
    }

    void Install() {
        RuneUsableHook::InstallAtOffset(RuneUsable);
        CanGlideHook::InstallAtOffset(CanGlide);
    }

    void OnFrame(bool on, bool glider) {
        s_Glider.store(glider, std::memory_order_relaxed);
        const bool changed = s_On.exchange(on, std::memory_order_acq_rel) != on;
        static bool s_Told = true;
        if (changed) {
            s_Next = 0;
            s_Told = false;
            if (on)
                s_Runes.store(0, std::memory_order_relaxed), s_Gliders.store(0, std::memory_order_relaxed);
        }
        bool mine = false;
        for (const bool m : s_Mine)
            mine |= m;
        const std::uint64_t now = coop::clock::NowMs();
        /* Een ander gebied of een laadscherm zet een paar verboden vanzelf uit : twee keer per seconde kijken. */
        if ((!on && !mine && s_Told) || now < s_Next)
            return;
        s_Next = now + 500;
        if (!Forbid(on) || s_Told)
            return;
        s_Told = true;
        if (on)
            Logging.Log("[botw-coop] minigame slot : dicht (runen, motor, krachten, eten, gebruiken, reizen%s)", glider ? "" : ", zweefdoek");
        else
            Logging.Log("[botw-coop] minigame slot : weer open, %d keer nee op een rune en %d keer op het zweefdoek", s_Runes.load(), s_Gliders.load());
    }

    std::uint64_t FilterPad(std::uint64_t buttons) {
        constexpr std::uint64_t ButtonL = 1ull << 6, Up = 1ull << 13, Down = 1ull << 15;
        if (!s_On.load(std::memory_order_acquire) || s_OpenPad.load(std::memory_order_relaxed) || (coop::game::PauseReasons() & coop::game::PauseMenu) != 0)
            return buttons;
        return buttons & ~(ButtonL | Up | Down);
    }

#ifdef COOP_REMOTE_PAD
    void DebugTell() {
        int set = 0;
        for (const char* name : Names)
            set += (coop::flags::Query(coop::flags::Crc32(name)) & 1) != 0;
        Logging.Log("[botw-coop] minigame slot (test) : %s, %d van %d verboden aan, %d keer nee op een rune, %d keer op het zweefdoek",
            s_On.load() ? "dicht" : "open", set, Count, s_Runes.load(), s_Gliders.load());
    }
    void DebugOpenPad(bool open) { s_OpenPad.store(open, std::memory_order_relaxed); }
#endif

}
