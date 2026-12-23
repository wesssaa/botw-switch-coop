#include "map_arrow.hpp"

#include "clock.hpp"
#include "game.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>

namespace coop::map_arrow {

    namespace {

        /*
         * Gelezen in main 1.9.0 :
         *   0xf64c08 : tekenen van een « MassDraw »-paneel. +0x1f0 / +0x1f8 aantal en « aan » (u8) per icoon,
         *              +0x200 / +0x208 beeld (u8 : icoon - 27), +0x218 plaats. Per icoon dat aan staat, op volgorde,
         *              een matrix [breedte 0 0 x / 0 hoogte 0 y / 0 0 0 0] en dan
         *   0xed4ecc : het vierkant tekenen (x2 = de matrix) ; alleen van daaruit aangeroepen.
         *   stempel+0x40 : zijn nummer in dat paneel (0xdab72c). Naam van een paneel : +0xb8.
         */
        constexpr std::uintptr_t MassDraw = 0xf64c08;
        constexpr std::uintptr_t DrawQuad = 0xed4ecc;
        constexpr const char* StampPane = "P_StampIcon_00";
        constexpr std::uint8_t ArrowFrame = 34 - 27;
        constexpr std::uint8_t DotFrame = 35 - 27;

        std::atomic<int> s_Index { -1 };              /* nummer van onze pijl, -1 : geen */
        std::atomic<std::uint64_t> s_Turn { 0 };      /* Turn, in een keer geschreven en gelezen : stand op het scherm */
        std::atomic<bool> s_Edge { false };           /* de punt aan de rand (schuiven) in plaats van de pijl (draaien) */

        Turn s_Up;                                    /* wat boven ligt, in de wereld (speldraad) */

        /* Alleen tijdens het tekenen (een tekenthread). */
        int s_Ours = -1;    /* hoeveelste vierkant van dit paneel */
        int s_Drawn = 0;
        std::atomic<int> s_Turned { 0 };

        template <typename T>
        T Read(std::uintptr_t address) {
            return *reinterpret_cast<const T*>(address);
        }

        int Ordinal(std::uintptr_t pane) {
            const int index = s_Index.load(std::memory_order_acquire);
            const auto count = Read<std::uint32_t>(pane + 0x1f0);
            const auto on = Read<const std::uint8_t*>(pane + 0x1f8);
            const auto frames = Read<const std::uint8_t*>(pane + 0x208);
            if (index < 0 || static_cast<std::uint32_t>(index) >= count || Read<std::uint32_t>(pane + 0x200) < count
                || on == nullptr || frames == nullptr || on[index] == 0
                || frames[index] != (s_Edge.load(std::memory_order_relaxed) ? DotFrame : ArrowFrame)
                || std::strncmp(reinterpret_cast<const char*>(pane + 0xb8), StampPane, 24) != 0)
                return -1;
            int before = 0;
            for (int i = 0; i < index; i++)
                before += on[i] != 0;
            return before;
        }

        HOOK_DEFINE_TRAMPOLINE(MassDrawHook) {
            static void Callback(std::uintptr_t pane, void* drawInfo) {
                s_Ours = Ordinal(pane);
                s_Drawn = 0;
                Orig(pane, drawInfo);
                s_Ours = -1;
            }
        };

        HOOK_DEFINE_TRAMPOLINE(DrawQuadHook) {
            static void Callback(void* context, void* texture, float* matrix, void* projection, void* uvScale, void* uvOffset,
                                 void* color, float value) {
                if (s_Ours >= 0 && s_Drawn++ == s_Ours) {
                    const Turn turn = std::bit_cast<Turn>(s_Turn.load(std::memory_order_relaxed));
                    if (s_Edge.load(std::memory_order_relaxed))
                        Push(matrix, turn);
                    else
                        Rotate(matrix, turn);
                    s_Turned.fetch_add(1, std::memory_order_relaxed);
                }
                Orig(context, texture, matrix, projection, uvScale, uvOffset, color, value);
            }
        };

    }

    void Install() {
        MassDrawHook::InstallAtOffset(MassDraw);
        DrawQuadHook::InstallAtOffset(DrawQuad);
        Logging.Log("[botw-coop] kaart : hooks voor de draaiende pijl geplaatst (main+0x%lx en main+0x%lx)", MassDraw, DrawQuad);
    }

    void SetUp(bool minimap) {
        float x = 0.0f, z = -1.0f;
        if (!minimap)
            s_Up = {};
        else if (coop::game::ReadCameraHeading(x, z))
            FromForward(x, z, s_Up);
    }

    void Set(std::uintptr_t stamp, float forwardX, float forwardZ) {
        constexpr float SmoothMs = 120.0f;    /* keuze : de standen komen tien keer per seconde */
        static Turn s_Now, s_Want;
        static std::uint64_t s_LastMs = 0, s_LogAt = 0;
        static bool s_Shown = false;
        const auto now = coop::clock::NowMs();
        const bool known = FromForward(forwardX, forwardZ, s_Want);
        if (stamp == 0 || !coop::game::CanReadMemory(stamp, 0x44)) {
            s_Index.store(-1, std::memory_order_release);
            s_Shown = false;
            return;
        }
        s_Now = s_Shown ? Toward(s_Now, s_Want, 1.0f - std::exp(-static_cast<float>(now - s_LastMs) / SmoothMs)) : s_Want;
        s_Shown = known || s_Shown;
        s_LastMs = now;
        s_Edge.store(false, std::memory_order_relaxed);
        s_Turn.store(std::bit_cast<std::uint64_t>(OnScreen(s_Now, s_Up)), std::memory_order_relaxed);
        const int index = Read<std::int32_t>(stamp + 0x40);
        s_Index.store(index, std::memory_order_release);
        if (now - s_LogAt >= 30000) {
            s_LogAt = now;
            const int degrees = (static_cast<int>(std::lround(std::atan2(-s_Now.m_Sin, s_Now.m_Cos) * 57.2957795f)) + 360) % 360;
            Logging.Log("[botw-coop] kaart : pijl van de partner draait mee, nu %d graden (0 = noord, 90 = oost), icoon nr.%d, %d keer gedraaid getekend",
                degrees, index, s_Turned.exchange(0, std::memory_order_relaxed));
        }
    }

    void SetEdge(std::uintptr_t stamp, float x, float z) {
        if (stamp == 0 || !coop::game::CanReadMemory(stamp, 0x44)) {
            s_Index.store(-1, std::memory_order_release);
            return;
        }
        Turn outward;
        FromForward(x, z, outward);
        s_Turn.store(std::bit_cast<std::uint64_t>(OnScreen(outward, s_Up)), std::memory_order_relaxed);
        s_Edge.store(true, std::memory_order_relaxed);
        s_Index.store(Read<std::int32_t>(stamp + 0x40), std::memory_order_release);
    }

}
