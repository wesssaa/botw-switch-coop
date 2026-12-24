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
         *   0xed4ecc : het vierkant tekenen (x2 = de matrix, x6 = kleur en doorzichtigheid, 4 floats 0..1 : de witte kleur van het
         *              materiaal, voor alle stempels dezelfde) ; alleen van daaruit aangeroepen.
         *   stempel+0x40 : zijn nummer in dat paneel (0xdab72c) ; +0x34 / +0x38 : plek vanuit het midden van de minimap, elk beeld
         *   door het spel berekend met de zoom van dat moment (0xd7b2e8). Naam van een paneel : +0xb8.
         */
        constexpr std::uintptr_t MassDraw = 0xf64c08;
        constexpr std::uintptr_t DrawQuad = 0xed4ecc;
        constexpr const char* StampPane = "P_StampIcon_00";
        constexpr std::uint8_t ArrowFrame = 34 - 27;
        constexpr std::uint8_t DotFrame = 35 - 27;

        /* Vlaggen horen bij m_Index : die wordt als laatste geschreven. */
        struct Entry {
            std::atomic<int> m_Index { -1 };              /* nummer van deze stempel in het paneel, -1 : geen */
            std::atomic<std::uint64_t> m_Turn { 0 };      /* Turn, in een keer geschreven en gelezen : stand op het scherm */
            std::atomic<std::uintptr_t> m_Stamp { 0 };
            std::atomic<std::uint32_t> m_Color { 0 };
            std::atomic<bool> m_Dot { false };            /* de punt in plaats van de pijl */
            std::atomic<bool> m_Edge { false };           /* de punt aan de rand (schuiven) */
        };
        Entry s_Entries[Stamps];
        std::atomic<float> s_EdgeRadius { 79.0f }, s_EdgePane { 0.9f };

        Turn s_Up;                                    /* wat boven ligt, in de wereld (speldraad) */

        /* Alleen tijdens het tekenen (een tekenthread). */
        int s_Ours[Stamps];     /* hoeveelste vierkant van dit paneel, -1 : staat er niet in */
        bool s_AnyOurs = false;
        int s_Drawn = 0;
        std::atomic<int> s_Turned { 0 };

        template <typename T>
        T Read(std::uintptr_t address) {
            return *reinterpret_cast<const T*>(address);
        }

        /* Zoekt onze stempels in dit paneel ; onwaar : er staat er geen. */
        bool FindOurs(std::uintptr_t pane) {
            const auto count = Read<std::uint32_t>(pane + 0x1f0);
            const auto on = Read<const std::uint8_t*>(pane + 0x1f8);
            const auto frames = Read<const std::uint8_t*>(pane + 0x208);
            if (Read<std::uint32_t>(pane + 0x200) < count || on == nullptr || frames == nullptr
                || std::strncmp(reinterpret_cast<const char*>(pane + 0xb8), StampPane, 24) != 0)
                return false;
            bool any = false;
            for (int k = 0; k < Stamps; k++) {
                const Entry& e = s_Entries[k];
                const int index = e.m_Index.load(std::memory_order_acquire);
                s_Ours[k] = -1;
                if (index < 0 || static_cast<std::uint32_t>(index) >= count || on[index] == 0
                    || frames[index] != (e.m_Dot.load(std::memory_order_relaxed) ? DotFrame : ArrowFrame))
                    continue;
                s_Ours[k] = 0;
                for (int i = 0; i < index; i++)
                    s_Ours[k] += on[i] != 0;
                any = true;
            }
            return any;
        }

        HOOK_DEFINE_TRAMPOLINE(MassDrawHook) {
            static void Callback(std::uintptr_t pane, void* drawInfo) {
                s_AnyOurs = FindOurs(pane);
                s_Drawn = 0;
                Orig(pane, drawInfo);
                s_AnyOurs = false;
            }
        };

        HOOK_DEFINE_TRAMPOLINE(DrawQuadHook) {
            static void Callback(void* context, void* texture, float* matrix, void* projection, void* uvScale, void* uvOffset,
                                 const float* color, float value) {
                if (!s_AnyOurs)
                    return Orig(context, texture, matrix, projection, uvScale, uvOffset, color, value);
                const int drawn = s_Drawn++;
                float tint[4];
                for (int k = 0; k < Stamps; k++) {
                    if (s_Ours[k] != drawn)
                        continue;
                    const Entry& e = s_Entries[k];
                    if (!e.m_Dot.load(std::memory_order_relaxed)) {
                        Rotate(matrix, std::bit_cast<Turn>(e.m_Turn.load(std::memory_order_relaxed)));
                    } else if (e.m_Edge.load(std::memory_order_relaxed)) {
                        const auto stamp = e.m_Stamp.load(std::memory_order_relaxed);
                        ToRim(matrix, Read<float>(stamp + 0x34), Read<float>(stamp + 0x38), s_EdgePane.load(std::memory_order_relaxed),
                            s_EdgeRadius.load(std::memory_order_relaxed));
                    }
                    const auto rgb = e.m_Color.load(std::memory_order_relaxed);
                    for (int c = 0; c < 3; c++)
                        tint[c] = static_cast<float>(rgb >> (16 - 8 * c) & 0xff) / 255.0f;
                    tint[3] = color[3];
                    color = tint;
                    s_Turned.fetch_add(1, std::memory_order_relaxed);
                    break;
                }
                Orig(context, texture, matrix, projection, uvScale, uvOffset, color, value);
            }
        };

        bool Usable(Entry& e, std::uintptr_t stamp) {
            if (stamp != 0 && coop::game::CanReadMemory(stamp, 0x44))
                return true;
            e.m_Index.store(-1, std::memory_order_release);
            return false;
        }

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

    void SetView(float radius, float pane) {
        s_EdgeRadius.store(radius, std::memory_order_relaxed);
        s_EdgePane.store(pane, std::memory_order_relaxed);
    }

    void SetArrow(int slot, std::uintptr_t stamp, float forwardX, float forwardZ, std::uint32_t color) {
        constexpr float SmoothMs = 120.0f;    /* keuze : de standen komen tien keer per seconde */
        struct Smooth {
            Turn m_Now, m_Want;
            std::uint64_t m_LastMs = 0;
            bool m_Shown = false;
        };
        static Smooth s_Smooth[Stamps];
        static std::uint64_t s_LogAt = 0;
        Entry& e = s_Entries[slot];
        Smooth& s = s_Smooth[slot];
        const auto now = coop::clock::NowMs();
        const bool known = FromForward(forwardX, forwardZ, s.m_Want);
        if (!Usable(e, stamp)) {
            s.m_Shown = false;
            return;
        }
        s.m_Now = s.m_Shown ? Toward(s.m_Now, s.m_Want, 1.0f - std::exp(-static_cast<float>(now - s.m_LastMs) / SmoothMs)) : s.m_Want;
        s.m_Shown = known || s.m_Shown;
        s.m_LastMs = now;
        e.m_Dot.store(false, std::memory_order_relaxed);
        e.m_Color.store(color, std::memory_order_relaxed);
        e.m_Turn.store(std::bit_cast<std::uint64_t>(OnScreen(s.m_Now, s_Up)), std::memory_order_relaxed);
        const int index = Read<std::int32_t>(stamp + 0x40);
        e.m_Index.store(index, std::memory_order_release);
        if (now - s_LogAt >= 30000) {
            s_LogAt = now;
            const int degrees = (static_cast<int>(std::lround(std::atan2(-s.m_Now.m_Sin, s.m_Now.m_Cos) * 57.2957795f)) + 360) % 360;
            Logging.Log("[botw-coop] kaart : pijl van de partner draait mee, nu %d graden (0 = noord, 90 = oost), icoon nr.%d, kleur %06x, %d keer getekend",
                degrees, index, color, s_Turned.exchange(0, std::memory_order_relaxed));
        }
    }

    void SetDot(int slot, std::uintptr_t stamp, bool edge, std::uint32_t color) {
        Entry& e = s_Entries[slot];
        if (!Usable(e, stamp))
            return;
        e.m_Stamp.store(stamp, std::memory_order_relaxed);
        e.m_Color.store(color, std::memory_order_relaxed);
        e.m_Edge.store(edge, std::memory_order_relaxed);
        e.m_Dot.store(true, std::memory_order_relaxed);
        e.m_Index.store(Read<std::int32_t>(stamp + 0x40), std::memory_order_release);
    }

}
