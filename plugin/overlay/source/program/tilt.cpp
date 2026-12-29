#include "tilt.hpp"

#include "clip_text.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "dynsym.hpp"
#include "game.hpp"
#include "key_icons.hpp"
#include "mouse_input.hpp"
#include "notify.hpp"
#include "seqvalue.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>

/* Zie tilt.hpp. Blad en golfclub in het spel gezien op 28-12-2026. */
namespace coop::tilt {

    namespace {

        /* nn::hid::SixAxisSensorState. Het spel vraagt hem elk beeld voor elke controller, ook buiten een heiligdom. */
        struct SixAxis {
            std::uint64_t m_Delta, m_Number;
            float m_Acceleration[3], m_Speed[3], m_Angle[3], m_Direction[9];
            std::uint32_t m_Attributes, m_Reserved;
        };
        static_assert(sizeof(SixAxis) == 0x60);

        SensorWatch s_Reading;                       /* alleen de draad die de controllers leest */
        coop::SeqValue<SensorWatch> s_Watch;
        std::atomic<std::uint32_t> s_Stick { 0 };    /* x en y, elk 16 bits */
        std::atomic<std::uint64_t> s_StickMs { 0 }, s_HeldMs { 0 }, s_ShowUntil { 0 }, s_GuideUntil { 0 };
        std::atomic<Kind> s_Kind { Kind::Board };
        constexpr std::uint64_t StaleMs = 100, HeldForMs = 250;

        HOOK_DEFINE_TRAMPOLINE(SixAxisHook) {
            static int Callback(SixAxis* out, int count, const void* handle) {
                const int n = Orig(out, count, handle);
                if (out != nullptr && n > 0) {
                    s_Reading.Read(coop::clock::NowMs(), out[0].m_Acceleration);
                    s_Watch.Store(s_Reading);
                }
                return n;
            }
        };

    }

    void Install() {
        const auto at = coop::dynsym::Find("_ZN2nn3hid22GetSixAxisSensorStatesEPNS0_18SixAxisSensorStateEiRKNS0_19SixAxisSensorHandleE");
        if (at == 0) {
            Logging.Log("[botw-coop] kantelen : bewegingssensor niet te volgen (symbool niet gevonden)");
            return;
        }
        SixAxisHook::InstallAtPtr(at);
        Logging.Log("[botw-coop] kantelen : klaar, de bewegingssensor wordt gevolgd");
    }

    void NoteStick(int x, int y) {
        /* Twee controllers verbonden : de stick die echt gebruikt wordt telt, niet de stille ernaast. */
        const std::uint64_t now = coop::clock::NowMs();
        const auto old = s_Stick.load(std::memory_order_relaxed);
        const int oldX = static_cast<std::int16_t>(old & 0xffff), oldY = static_cast<std::int16_t>(old >> 16);
        const auto size = [](int a, int b) { return static_cast<std::int64_t>(a) * a + static_cast<std::int64_t>(b) * b; };
        if (size(x, y) < size(oldX, oldY) / 4 && now < s_StickMs.load(std::memory_order_relaxed) + StaleMs)
            return;
        const auto part = [](int v) { return static_cast<std::uint32_t>(static_cast<std::uint16_t>(v < -32767 ? -32767 : v > 32767 ? 32767 : v)); };
        s_Stick.store(part(x) | part(y) << 16, std::memory_order_relaxed);
        s_StickMs.store(now, std::memory_order_relaxed);
    }

    Lean HeldStick(std::uint64_t now, bool fresh, Kind kind) {
        static Stick s_Tilt;
        static std::uint64_t s_Last = 0;
        if (fresh) {
            s_Tilt.Reset();
            s_Last = now;
        }
        s_Kind.store(kind, std::memory_order_relaxed);
        s_HeldMs.store(now, std::memory_order_relaxed);
        const auto stick = now < s_StickMs.load(std::memory_order_relaxed) + 3 * StaleMs ? s_Stick.load(std::memory_order_relaxed) : 0u;
        const float seconds = static_cast<float>(now - s_Last) / 1000.0f;
        s_Last = now;
        return s_Tilt.Step(seconds, static_cast<float>(static_cast<std::int16_t>(stick & 0xffff)) / 32767.0f,
            static_cast<float>(static_cast<std::int16_t>(stick >> 16)) / 32767.0f, kind);
    }

    SensorWatch::State Sensor(std::uint64_t now) {
        SensorWatch watch;
        for (int i = 0; i < 8; i++)
            if (s_Watch.TryLoad(watch))
                return watch.Now(now);
        return SensorWatch::State::Unknown;
    }

    void OnFrame(float distance) {
        static Hint s_Hint;
        const std::uint64_t now = coop::clock::NowMs(), at = s_HeldMs.load(std::memory_order_relaxed);
        const bool held = at != 0 && now < at + HeldForMs, missing = Sensor(now) == SensorWatch::State::Missing;
        if (missing && (held || (distance >= 0.0f && distance < Hint::NearM + 2.0f)))
            s_GuideUntil.store(now + 1000, std::memory_order_relaxed);
        const auto say = s_Hint.Step(now, held, distance, missing);
        if (say == Hint::Say::Nothing) {
            if (!held && distance < 0.0f)
                s_ShowUntil.store(0, std::memory_order_relaxed);
            return;
        }
        const bool mouse = coop::mouse_input::MouseActive();
        coop::notify::Post(Text(say, s_Kind.load(std::memory_order_relaxed), mouse, coop::config::g_English));
        if (say == Hint::Say::Held)
            s_ShowUntil.store(now + Hint::ShowMs, std::memory_order_relaxed);
        Logging.Log("[botw-coop] kantelen : uitleg in beeld (%s, bord op %.1f m, bewegingssensor %s, muis %d)", say == Hint::Say::Held ? "vastgepakt" : "naast het bord",
            static_cast<double>(distance), missing ? "ontbreekt" : "aanwezig of onbekend", mouse ? 1 : 0);
    }

    bool GuideText(char* out, std::size_t cap) {
        if (coop::clock::NowMs() >= s_GuideUntil.load(std::memory_order_relaxed))
            return false;
        coop::key_icons::Fill(Guide(coop::config::g_English), out, cap);
        return true;
    }

    bool HintText(char* out, std::size_t cap) {
        const std::uint64_t now = coop::clock::NowMs();
        if (now >= s_ShowUntil.load(std::memory_order_relaxed) || now >= s_HeldMs.load(std::memory_order_relaxed) + HeldForMs)
            return false;
        char filled[96];
        coop::key_icons::Fill(Short(s_Kind.load(std::memory_order_relaxed), coop::config::g_English), filled, sizeof(filled));
        coop::ClipText(out, cap, filled, 24);
        return true;
    }

}
