#include "mouse_input.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "seqvalue.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>
#include <cmath>
#include <cstring>

/* De camera van het spel staat op de plekken hieronder in x19 of x20 ; x30 zegt welke camera het is. Bij een kantelpuzzel staat
   de actie in x20. */
extern "C" {
    [[gnu::visibility("hidden")]] void coop_mouse_camera(float* stick);
    [[gnu::visibility("hidden")]] void* coop_mouse_sensor();
    [[gnu::visibility("hidden"), gnu::used]] void* coop_mouse_sensor_c(std::uintptr_t action);
    [[gnu::visibility("hidden"), gnu::used]] void coop_mouse_camera_c(float* stick, std::uintptr_t x19, std::uintptr_t x20, std::uintptr_t back);
}
asm(R"(
    .pushsection .text.coop_mouse_camera, "ax", %progbits
    .align 2
    .global coop_mouse_camera
    .hidden coop_mouse_camera
    .type coop_mouse_camera, %function
coop_mouse_camera:
    mov x1, x19
    mov x2, x20
    mov x3, x30
    b coop_mouse_camera_c
    .global coop_mouse_sensor
    .hidden coop_mouse_sensor
    .type coop_mouse_sensor, %function
coop_mouse_sensor:
    mov x0, x20
    b coop_mouse_sensor_c
    .popsection
)");

namespace coop::mouse_input {

    namespace {

        struct Latest {
            coop::mouse::Sample m_Sample;
            std::uint64_t m_Ms = 0;       /* 0 : geen verbinding */
        };
        coop::SeqValue<Latest> s_Latest;

        /* De launcher meldt zich elke 0,1 s, ook als er niets beweegt. Blijft hij langer weg, dan alles los. */
        constexpr std::uint64_t StaleMs = 500;

        /* Is er iets te kiezen op deze balk ? Zonder kan het spel hem niet openen en zou de tik de camera draaien. */
        bool Filled(std::uint64_t cross, bool aim) {
            if (!coop::game::IsWorldReady())
                return false;
            if (cross == coop::mouse::CrossUp)
                return true;   /* de runes : het spel laat de balk pas zien als je ze hebt */
            /* Soorten in de tas : 0 zwaard, 1 boog, 2 pijl, 3 schild (game.hpp, PouchEntry). */
            const std::uint32_t type = cross == coop::mouse::CrossLeft ? (aim ? 2u : 3u) : (aim ? 1u : 0u);
            coop::game::PouchEntry item;
            return coop::game::ReadPouch(&item, 1, 1u << type) != 0;   /* onleesbaar (-1) : het spel laten beslissen */
        }

        /* Van het lezen van de controller naar de camera, misschien op een andere draad : nog te draaien, in 1/100000 graad. */
        constexpr float Units = 100000.0f;
        std::atomic<std::int32_t> s_Right { 0 }, s_Up { 0 };
        std::atomic<std::uint64_t> s_TakenMs { 0 };   /* wanneer een camera er voor het laatst naar vroeg */
        std::atomic<std::uint64_t> s_OursMs { 0 };    /* wanneer de rechterstick voor het laatst van de muis was */
        std::atomic<bool> s_Mouse { false };

        /* Vraagt er zo lang geen camera om (filmpje, gesprek, laden), dan is de beweging vervallen en springt er later niets. */
        constexpr std::uint64_t ForgetMs = 250;
        constexpr std::uint64_t OursMs = 80;

        void ClearTurn() {
            s_Right.store(0, std::memory_order_relaxed);
            s_Up.store(0, std::memory_order_relaxed);
        }

        void AddTurn(std::uint64_t now, const coop::mouse::Turn& turn) {
            if (now - s_TakenMs.load(std::memory_order_relaxed) > ForgetMs)
                ClearTurn();
            const auto units = [](float v) { return static_cast<std::int32_t>(coop::mouse::Clamp(v, -360.0f, 360.0f) * Units); };
            s_Right.fetch_add(units(turn.m_Right), std::memory_order_relaxed);
            s_Up.fetch_add(units(turn.m_Up), std::memory_order_relaxed);
        }

        /* Spelcode 1.9.0. */
        constexpr std::uintptr_t CameraStick = 0xd57fe0, TiltSpeed = 0xd59c60, SideSpeed = 0xd59cd0, FrameLength = 0x56fcd0, FrameTimer = 0x1e93890;
        constexpr std::uint32_t BranchLink(std::int64_t distance) { return 0x94000000u | (static_cast<std::uint32_t>(distance >> 2) & 0x3ffffffu); }

        /* Hoe een camera de stick op en neer omrekent. */
        enum class Tilt { Linear, Rate, Square };
        struct CameraSite {
            const char* m_Name;
            std::uintptr_t m_Site;       /* bl CameraStick */
            bool m_X20;                  /* de camera staat in x20, anders x19 */
            std::uint16_t m_TiltScale, m_SideScale;   /* wijzers naar de eigen schaal, 0 : 1 */
            Tilt m_Tilt = Tilt::Linear;
            std::uintptr_t m_Rate = 0;                /* hoek -> eigen schaal van 0 tot 1 */
            std::uint16_t m_Angle = 0, m_Low = 0, m_High = 0;
            std::uint16_t m_Ease = 0;                 /* het spel laat de stick na het begin langzaam meetellen */
        };
        constexpr CameraSite Cameras[] = {
            { "volgen",       0xbf4f94, true,  664, 672, Tilt::Square, 0xbf4ca4, 476, 460, 464, 556 },
            { "richten",      0xbf0a40, false, 712, 720 },
            { "richten 2",    0xbf2af4, false, 696, 704, Tilt::Rate, 0xbf3334, 296, 856, 860 },
            { "klimmen",      0xbf890c, false, 448, 456 },
            { "fototoestel",  0xc0d37c, false, 0, 0 },
            { "paard",        0xc0e39c, true,  0, 0 },
            { "motor",        0xc14494, false, 0, 0 },
            { "schildsurfen", 0xc1a3d4, false, 584, 592, Tilt::Square, 0xc1a19c, 436, 768, 772 },
            { "volgen van een doel", 0xc1f8e0, true, 0, 0 },
            { "achter Link",  0xc1d048, true,  0, 0 },
        };

        std::uintptr_t s_Base = 0;
        std::atomic<std::uint32_t> s_Told { 0 };

        float& At(std::uintptr_t camera, std::uint16_t offset) { return *reinterpret_cast<float*>(camera + offset); }

        float Scale(std::uintptr_t camera, std::uint16_t offset) {
            if (offset == 0)
                return 1.0f;
            const auto* p = *reinterpret_cast<const float* const*>(camera + offset);
            return p == nullptr ? 0.0f : coop::mouse::Abs(*p);
        }

        /* Het spel vraagt voor deze camera de rechterstick. Met de muis : de stick die precies de gevraagde graden geeft. */
        void OnCameraStick(float* stick, std::uintptr_t x19, std::uintptr_t x20, std::uintptr_t back) {
            using namespace coop::mouse;
            reinterpret_cast<void (*)(float*)>(s_Base + CameraStick)(stick);
            if (!s_Mouse.load(std::memory_order_relaxed))
                return;
            const std::uint64_t now = coop::clock::NowMs();
            s_TakenMs.store(now, std::memory_order_relaxed);
            const float right = static_cast<float>(s_Right.exchange(0, std::memory_order_relaxed)) / Units;
            const float up = static_cast<float>(s_Up.exchange(0, std::memory_order_relaxed)) / Units;
            const CameraSite* site = nullptr;
            for (const auto& c : Cameras)
                if (s_Base + c.m_Site + 4 == back)
                    site = &c;
            if (site == nullptr)
                return;
            if (right == 0.0f && up == 0.0f) {
                /* De nagedane stick is voor camera's die niet in de lijst staan ; een echte stick blijft gewoon werken. */
                if (now < s_OursMs.load(std::memory_order_relaxed) + OursMs)
                    stick[0] = stick[1] = 0.0f;
                return;
            }
            const std::uintptr_t camera = site->m_X20 ? x20 : x19;
            void* timer = *reinterpret_cast<void* const*>(s_Base + FrameTimer);
            if (timer == nullptr)
                return;
            const float frame = reinterpret_cast<float (*)(void*)>(s_Base + FrameLength)(timer);
            const float side = reinterpret_cast<float (*)()>(s_Base + SideSpeed)() * Scale(camera, site->m_SideScale) * frame;
            const float tilt = reinterpret_cast<float (*)()>(s_Base + TiltSpeed)() * Scale(camera, site->m_TiltScale) * frame;
            float x = LinearStick(right, side), y = 0.0f;
            if (site->m_Tilt == Tilt::Linear) {
                y = LinearStick(up, tilt);
            } else if (const float low = At(camera, site->m_Low), high = At(camera, site->m_High); up != 0.0f && low < high) {
                const auto rate = reinterpret_cast<float (*)(std::uintptr_t, float)>(s_Base + site->m_Rate);
                const float angle = Clamp(At(camera, site->m_Angle), low, high);
                const float change = rate(camera, TiltAfter(angle, up, low, high)) - rate(camera, angle);
                y = site->m_Tilt == Tilt::Square ? SquareStick(change, tilt) : LinearStick(-change * (high - low), tilt);
            }
            if (!std::isfinite(x) || !std::isfinite(y))
                return;
            if (y == 0.0f && site->m_Tilt != Tilt::Linear)
                y = HoldStick;
            if (site->m_Ease != 0)
                At(camera, site->m_Ease) = 1.0f;
            stick[0] = x;
            stick[1] = y;
            const std::uint32_t bit = 1u << (site - Cameras);
            if ((s_Told.fetch_or(bit, std::memory_order_relaxed) & bit) == 0)
                Logging.Log("[botw-coop] muis : draait camera '%s' rechtstreeks (%.2f opzij, %.2f omhoog ; stick %.2f %.2f, beeld %.2f)", site->m_Name,
                    static_cast<double>(right), static_cast<double>(up), static_cast<double>(x), static_cast<double>(y), static_cast<double>(frame));
        }

        /*
         * Kantelpuzzel : zolang Link het bord vasthoudt vraagt DungeonRotateGyro::calc_ (0x634490) elk beeld de stand van de
         * controller. Met de muis krijgt hij de onze. Snelheid, vloeiend volgen en de botsingen blijven van het spel, en de partner
         * krijgt de stand van het blad gewoon via gyro.cpp.
         */
        constexpr std::uintptr_t SensorSite = 0x6344ec, Sensor = 0xcf6e5c;
        constexpr std::uint16_t Action_Actor = 0x08, Action_Grip = 0x98, Action_Link = 0xbc, Actor_Matrix = 0x3d0, Sensor_Matrix = 0x38;
        constexpr std::uint64_t LeanMs = 250;   /* zo lang na de laatste vraag is de muis nog van het blad */

        std::atomic<std::int32_t> s_LeanRight { 0 }, s_LeanForward { 0 }, s_LeanSpin { 0 };   /* in 1/100000 graad */
        std::atomic<std::uint64_t> s_LeanUntil { 0 };
        std::uintptr_t s_LeanAction = 0;        /* alleen de draad die het blad rekent */

        void AddLean(std::atomic<std::int32_t>& to, float degrees) {
            const float v = static_cast<float>(to.load(std::memory_order_relaxed)) / Units + degrees;
            to.store(static_cast<std::int32_t>(coop::mouse::Clamp(v, -coop::mouse::MostLean, coop::mouse::MostLean) * Units), std::memory_order_relaxed);
        }

        void* OnSensor(std::uintptr_t action) {
            using namespace coop::mouse;
            void* const real = reinterpret_cast<void* (*)()>(s_Base + Sensor)();
            if (!s_Mouse.load(std::memory_order_relaxed)) {
                s_LeanUntil.store(0, std::memory_order_relaxed);
                return real;
            }
            const std::uint64_t now = coop::clock::NowMs();
            const bool fresh = now >= s_LeanUntil.load(std::memory_order_relaxed) || action != s_LeanAction;
            if (fresh) {   /* net vastgepakt : het blad begint recht, zoals met een controller */
                s_LeanAction = action;
                s_LeanRight.store(0, std::memory_order_relaxed);
                s_LeanForward.store(0, std::memory_order_relaxed);
                s_LeanSpin.store(0, std::memory_order_relaxed);
            }
            s_LeanUntil.store(now + LeanMs, std::memory_order_relaxed);
            static float s_X = 0.0f, s_Z = 0.0f;
            if (float x = 0.0f, z = 0.0f; coop::game::ReadCameraHeading(x, z)) {
                s_X = x;
                s_Z = z;
            } else if (fresh) {   /* geen camera : dan zoals Link kijkt */
                s_X = At(action, Action_Link + 8);
                s_Z = At(action, Action_Link + 32);
            }
            Matrix board, link, grip;
            const auto actor = *reinterpret_cast<const std::uintptr_t*>(action + Action_Actor);
            for (std::uint16_t i = 0; i < 9; i++) {
                board.m[i] = At(actor, static_cast<std::uint16_t>(Actor_Matrix + i / 3 * 16 + i % 3 * 4));
                link.m[i] = At(action, static_cast<std::uint16_t>(Action_Link + i * 4));
                grip.m[i] = At(action, static_cast<std::uint16_t>(Action_Grip + i * 4));
            }
            const Lean lean { static_cast<float>(s_LeanRight.load(std::memory_order_relaxed)) / Units,
                static_cast<float>(s_LeanForward.load(std::memory_order_relaxed)) / Units, static_cast<float>(s_LeanSpin.load(std::memory_order_relaxed)) / Units };
            const Matrix sensor = SensorFor(lean, s_X, s_Z, board, link, grip);
            for (const float v : sensor.m)
                if (!std::isfinite(v))
                    return real;
            /* Het spel leest hier alleen de negen getallen uit, meteen hierna. */
            alignas(16) static std::uint8_t s_Sensor[0xa0] = {};
            std::memcpy(s_Sensor + Sensor_Matrix, sensor.m, sizeof(sensor.m));
            static int s_Logs = 0;
            static std::uint64_t s_LogMs = 0;
            if ((fresh || now - s_LogMs > 2000) && s_Logs < 60) {
                s_Logs++;
                s_LogMs = now;
                Logging.Log("[botw-coop] muis : kantelt het blad%s (%.1f opzij, %.1f naar voren, %.1f rond)", fresh ? ", net vastgepakt" : "",
                    static_cast<double>(lean.m_Right), static_cast<double>(lean.m_Forward), static_cast<double>(lean.m_Spin));
            }
            return s_Sensor;
        }

        void InstallSensor() {
            const auto distance = static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(&coop_mouse_sensor)) - static_cast<std::int64_t>(s_Base + SensorSite);
            if (*reinterpret_cast<const std::uint32_t*>(s_Base + SensorSite) != BranchLink(static_cast<std::int64_t>(Sensor) - static_cast<std::int64_t>(SensorSite))
                || distance >= 0x8000000 || distance < -0x8000000) {
                Logging.Log("[botw-coop] muis : kantelpuzzels niet verlegd (afstand %ld)", static_cast<long>(distance));
                return;
            }
            exl::patch::CodePatcher patcher(SensorSite);
            patcher.Write<std::uint32_t>(BranchLink(distance));
            Logging.Log("[botw-coop] muis : kantelpuzzels klaar voor de muis");
        }

    }

    void Install() {
        s_Base = exl::util::GetMainModuleInfo().m_Total.m_Start;
        InstallSensor();
        const auto to = reinterpret_cast<std::uintptr_t>(&coop_mouse_camera);
        /* Alles of niets : zonder draait de muis via de nagedane stick, zoals eerst. */
        for (const auto& c : Cameras) {
            const auto distance = static_cast<std::int64_t>(to) - static_cast<std::int64_t>(s_Base + c.m_Site);
            if (*reinterpret_cast<const std::uint32_t*>(s_Base + c.m_Site) != BranchLink(static_cast<std::int64_t>(CameraStick) - static_cast<std::int64_t>(c.m_Site))
                || distance >= 0x8000000 || distance < -0x8000000) {
                Logging.Log("[botw-coop] muis : camera '%s' niet verlegd (afstand %ld), de muis draait via de stick", c.m_Name, static_cast<long>(distance));
                return;
            }
        }
        for (const auto& c : Cameras) {
            exl::patch::CodePatcher patcher(c.m_Site);
            patcher.Write<std::uint32_t>(BranchLink(static_cast<std::int64_t>(to) - static_cast<std::int64_t>(s_Base + c.m_Site)));
        }
        Logging.Log("[botw-coop] muis : %d camera's klaar voor de muis", static_cast<int>(sizeof(Cameras) / sizeof(Cameras[0])));
    }

    /* Voor het stukje asm hierboven. */
    void* SensorFor(std::uintptr_t action) { return OnSensor(action); }
    void CameraStickFor(float* stick, std::uintptr_t x19, std::uintptr_t x20, std::uintptr_t back) { OnCameraStick(stick, x19, x20, back); }

    void Store(const coop::mouse::Sample& sample) { s_Latest.Store({ sample, coop::clock::NowMs() }); }
    void Lost() { s_Latest.Store({}); }

    bool Read(std::uint64_t buttons, Output& out) {
        static coop::mouse::Player s_Player;
        static coop::mouse::Sample s_Seen;
        static bool s_Active = false;
        static std::uint64_t s_LastUs = 0;
        static Output s_Out;
        if (coop::config::g_MousePort.load(std::memory_order_relaxed) == 0) {
            s_Mouse.store(false, std::memory_order_relaxed);
            return false;
        }
        const std::uint64_t nowUs = coop::clock::NowUs(), now = nowUs / 1000;
        /* Het spel leest de controller een paar keer per beeld : maar een keer verder rekenen. */
        if (s_Active && nowUs - s_LastUs < 5000) {
            out = s_Out;
            return true;
        }
        Latest latest;
        if (!s_Latest.TryLoad(latest)) {
            out = s_Out;
            return s_Active;
        }
        const auto& s = latest.m_Sample;
        if (latest.m_Ms == 0 || (now > latest.m_Ms && now - latest.m_Ms > StaleMs) || !s.m_Grabbed) {
            if (s_Active)
                Logging.Log("[botw-coop] muis : los");
            s_Active = false;
            s_Mouse.store(false, std::memory_order_relaxed);
            ClearTurn();
            s_Player.Reset();
            s_Out = {};
            return false;
        }
        if (!s_Active) {
            Logging.Log("[botw-coop] muis : bestuurt de camera (snelheid %d, boog %d, dode zone %d, nadraaien %d ms, omgekeerd %d)",
                s.m_Tuning.m_Speed, s.m_Tuning.m_Aim, s.m_Tuning.m_Dead, s.m_Tuning.m_TailMs, s.m_Tuning.m_Invert ? 1 : 0);
            s_Active = true;
            ClearTurn();
            s_Mouse.store(true, std::memory_order_relaxed);
            s_Seen = s;
            s_LastUs = nowUs;
        }
        int dx = static_cast<std::int32_t>(s.m_X - s_Seen.m_X), dy = static_cast<std::int32_t>(s.m_Y - s_Seen.m_Y);
        int wheel = static_cast<std::int32_t>(s.m_Wheel - s_Seen.m_Wheel);
        s_Seen = s;
        const float dt = static_cast<float>(nowUs - s_LastUs) / 1000.0f;
        s_LastUs = nowUs;

        if (now < s_LeanUntil.load(std::memory_order_relaxed)) {
            /* Link houdt een kantelpuzzel vast : de muis is van het blad, niet van de camera of de keuzebalk. */
            const auto turn = coop::mouse::TurnOf(dx, dy, false, s.m_Tuning);
            AddLean(s_LeanRight, turn.m_Right);
            AddLean(s_LeanForward, s.m_Tuning.m_Invert ? -turn.m_Up : turn.m_Up);   /* naar voren blijft naar voren */
            AddLean(s_LeanSpin, static_cast<float>(wheel) * coop::mouse::SpinPerNotch);
            dx = dy = wheel = 0;
        }

        const std::uint64_t all = buttons | s.m_Buttons;
        const bool menu = (coop::game::PauseReasons() & coop::game::PauseMenu) != 0;
        const std::uint64_t wanted = s_Player.Wanted(all, wheel, menu);
        const auto r = s_Player.Step(now, dt, all, dx, dy, wheel, menu, wanted == 0 || Filled(wanted, (all & coop::mouse::ButtonZR) != 0), s.m_Tuning);
        if (r.m_Camera)
            AddTurn(now, r.m_Turn);
        else
            ClearTurn();
        if (r.m_Stick)
            s_OursMs.store(now, std::memory_order_relaxed);
        s_Out.m_Buttons = s.m_Buttons | r.m_Buttons | (r.m_Stick ? coop::mouse::StickBits(r.m_X, r.m_Y) : 0);
        s_Out.m_Stick = r.m_Stick;
        s_Out.m_StickRX = static_cast<int>(coop::mouse::Clamp(r.m_X, -1.0f, 1.0f) * 32767.0f);
        s_Out.m_StickRY = static_cast<int>(coop::mouse::Clamp(r.m_Y, -1.0f, 1.0f) * 32767.0f);
        out = s_Out;
        return true;
    }

}

void* coop_mouse_sensor_c(std::uintptr_t action) { return coop::mouse_input::SensorFor(action); }
void coop_mouse_camera_c(float* stick, std::uintptr_t x19, std::uintptr_t x20, std::uintptr_t back) { coop::mouse_input::CameraStickFor(stick, x19, x20, back); }
