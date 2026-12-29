#include "mouse_input.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "horse.hpp"
#include "menu_give.hpp"
#include "minigame_signs.hpp"
#include "mouse_menu_rules.hpp"
#include "notify.hpp"
#include "rune_share.hpp"
#include "seqvalue.hpp"
#include "tilt.hpp"
#include "vehicle.hpp"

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
        coop::SeqValue<coop::mouse::Keys> s_Keys;
        std::atomic<int> s_BowPlaces { 0 };
        std::atomic<bool> s_Whistle { false };

        /* De launcher meldt zich elke 0,1 s, ook als er niets beweegt. Blijft hij langer weg, dan alles los. */
        constexpr std::uint64_t StaleMs = 500;

        coop::situation::Layout s_Layout;              /* alleen de speldraad */
        std::atomic<coop::situation::Kind> s_Situation { coop::situation::Kind::Normal }, s_Under { coop::situation::Kind::Normal };
        std::atomic<bool> s_Asked { false };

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

        /* ---- Menu's (mouse_menu_rules.hpp) ---- */

        coop::mouse::ScreenWatch s_Watch;
        coop::mouse::Clicks s_Clicks;
        coop::mouse::Slide s_Slide;
        std::atomic<coop::mouse::Screen> s_InView { coop::mouse::Screen::None };
        coop::mouse::Category s_Category;
        std::atomic<std::uint64_t> s_PanAskedMs { 0 };             /* wanneer het spel voor het laatst de kaart wilde schuiven */
        std::atomic<std::int32_t> s_PanX { 0 }, s_PanY { 0 };      /* nog te schuiven, in 1/1000 punt ; y omhoog */
        constexpr float PanUnits = 1000.0f;

        void ClearPan() {
            s_PanX.store(0, std::memory_order_relaxed);
            s_PanY.store(0, std::memory_order_relaxed);
        }
        void AddPan(int dx, int dy, int speed) {
            const float scale = coop::mouse::PanPerCount * static_cast<float>(speed) / 100.0f * PanUnits;
            const auto units = [scale](int v) { return static_cast<std::int32_t>(coop::mouse::Clamp(static_cast<float>(v) * scale, -2000.0f * PanUnits, 2000.0f * PanUnits)); };
            s_PanX.fetch_add(units(dx), std::memory_order_relaxed);
            s_PanY.fetch_add(units(-dy), std::memory_order_relaxed);
        }

        /* Kaart : het scherm staat aan en het is niet de minimap (het scherm kan na het sluiten op "gaat dicht" blijven staan). */
        bool LargeMap() {
            coop::game::MinimapView view;
            return coop::game::IsMapScreenActive() && coop::game::ReadMinimapView(view) && view.m_Large;
        }

        /* Een gesprek met keuzes, een winkel of ons eigen bord. Alleen het tekstvenster telt, want een gebeurtenis kan ook gewoon spelen zijn. */
        bool Talking() {
            return coop::game::IsWorldReady() && (coop::cutscene::IsEventActive() || coop::minigame_signs::HoldPads()) && coop::notify::IsDialogueOpen();
        }

        /* Titelscherm, winkel, opties, vensters met Ja en Nee. */
        bool Choosing() {
            const bool free = coop::game::IsWorldReady() && !coop::cutscene::IsEventActive() && coop::game::PauseReasons() == 0;
            const char* name = coop::mouse::ChoiceOpen(coop::game::HasPlayer(), free, [](int index) { return coop::game::IsScreenOpen(index); });
            static const char* s_Name = nullptr;
            static int s_Logs = 0;
            if (name != s_Name && name != nullptr && s_Logs++ < 100)
                Logging.Log("[botw-coop] muis : kiezen in %s", name);
            s_Name = name;
            return name != nullptr;
        }

        /* Steeds twee dingen van het spel die allebei moeten kloppen, anders de gewone toetsen. */
        coop::situation::Kind Look() {
            using coop::situation::Kind;
            if (!coop::game::IsWorldReady())
                return Kind::Normal;
            const auto stand = coop::anim_state::Local();
            if (stand == coop::anim_state::Bike || stand == coop::anim_state::Wheelie)
                return coop::vehicle::OnBike() ? Kind::Motor : Kind::Normal;
            if (stand == coop::anim_state::Horse)
                return coop::horse::OnHorse() ? Kind::Horse : Kind::Normal;
            return coop::rune_share::HoldsMetal() ? Kind::Magnesis : Kind::Normal;
        }

        /* playing : geen menu, gesprek of keuze in beeld. */
        coop::situation::Kind LookAgain(bool known, bool playing) {
            using coop::situation::Kind;
            const Kind under = known ? Look() : Kind::Normal, now = playing && !coop::cutscene::IsEventActive() ? under : Kind::Normal;
            static int s_Logs = 0;
            if (now != s_Situation.load(std::memory_order_relaxed) && s_Logs++ < 300)
                Logging.Log("[botw-coop] muis : situatie %s%s", coop::situation::Names[static_cast<int>(now)], under != now ? " (menu of gesprek)" : "");
            s_Under.store(under, std::memory_order_relaxed);
            s_Situation.store(now, std::memory_order_relaxed);
            return now;
        }

        void ResetMenu() {
            s_Watch = {};
            s_Clicks = {};
            s_Slide = {};
            s_Category.Reset();
            ClearPan();
        }

        void TellMenu(coop::mouse::Screen screen, const coop::mouse::Slide::Out& slide) {
            using coop::mouse::Clicks;
            using coop::mouse::Screen;
            static Screen s_Was = Screen::None;
            static Clicks::Role s_Left = Clicks::Role::Up, s_Right = Clicks::Role::Up;
            static int s_Logs = 0;
            constexpr const char* Names[] = { "spelen", "gesprek of keuze", "menu", "kaart" };
            const auto tell = [&](const char* button, Clicks::Role& was, Clicks::Role now, const char* gives) {
                if (now != was && (now == Clicks::Role::Menu || now == Clicks::Role::Dead) && s_Logs++ < 400)
                    Logging.Log("[botw-coop] muis : klik %s %s", button, now == Clicks::Role::Menu ? gives : "telt niet, het menu is net dicht");
                was = now;
            };
            tell("links", s_Left, s_Clicks.Left(), "is A");
            tell("rechts", s_Right, s_Clicks.Right(), "is B");
            if (screen != s_Was && s_Logs++ < 400)
                Logging.Log("[botw-coop] muis : in beeld %s -> %s", Names[static_cast<int>(s_Was)], Names[static_cast<int>(screen)]);
            s_Was = screen;
#ifdef COOP_TEST_KIT
            static int s_X = 0, s_Y = 0, s_Count = 0;
            if ((slide.m_X != 0 || slide.m_Y != 0) && (slide.m_X != s_X || slide.m_Y != s_Y))
                Logging.Log("[botw-coop] muis : keuze %s (%d)", slide.m_X > 0 ? "rechts" : slide.m_X < 0 ? "links" : slide.m_Y > 0 ? "omhoog" : "omlaag", ++s_Count);
            s_X = slide.m_X;
            s_Y = slide.m_Y;
#else
            (void)slide;
#endif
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
         * controller. Met de muis krijgt hij de onze, en de linkerstick (tilt.cpp) komt er bovenop. Snelheid, vloeiend volgen en de
         * botsingen blijven van het spel, en de partner krijgt de stand van het blad gewoon via gyro.cpp. Zonder sensor staan er bij
         * het spel alleen nullen : dan komt de hele stand van ons, ook recht, anders klapt het blad om.
         */
        constexpr std::uintptr_t SensorSite = 0x6344ec, Sensor = 0xcf6e5c;
        constexpr std::uint16_t Action_Actor = 0x08, Action_Grip = 0x98, Action_Link = 0xbc, Action_Board = 0x74, Actor_Matrix = 0x3d0, Sensor_Matrix = 0x38;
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
            const bool mouse = s_Mouse.load(std::memory_order_relaxed);
            const std::uint64_t now = coop::clock::NowMs();
            const bool fresh = now >= s_LeanUntil.load(std::memory_order_relaxed) || action != s_LeanAction;
            const auto actor = *reinterpret_cast<const std::uintptr_t*>(action + Action_Actor);
            static auto s_Kind = coop::tilt::Kind::Board;
            if (fresh)
                s_Kind = coop::tilt::KindOf(coop::game::GetActorName(actor));
            if (fresh || !mouse) {   /* net vastgepakt : het blad begint recht, zoals met een controller */
                s_LeanAction = action;
                s_LeanRight.store(0, std::memory_order_relaxed);
                s_LeanForward.store(0, std::memory_order_relaxed);
                s_LeanSpin.store(0, std::memory_order_relaxed);
            }
            s_LeanUntil.store(now + LeanMs, std::memory_order_relaxed);
            const Lean stick = coop::tilt::HeldStick(now, fresh, s_Kind);
            static float s_X = 0.0f, s_Z = 0.0f;
            if (float x = 0.0f, z = 0.0f; coop::game::ReadCameraHeading(x, z)) {
                s_X = x;
                s_Z = z;
            } else if (fresh) {   /* geen camera : dan zoals Link kijkt */
                s_X = At(action, Action_Link + 8);
                s_Z = At(action, Action_Link + 32);
            }
            Matrix board, link, grip;
            for (std::uint16_t i = 0; i < 9; i++) {
                board.m[i] = At(actor, static_cast<std::uint16_t>(Actor_Matrix + i / 3 * 16 + i % 3 * 4));
                link.m[i] = At(action, static_cast<std::uint16_t>(Action_Link + i * 4));
                grip.m[i] = At(action, static_cast<std::uint16_t>(Action_Grip + i * 4));
            }
            Matrix measured;
            for (std::uint16_t i = 0; real != nullptr && i < 9; i++)
                measured.m[i] = At(reinterpret_cast<std::uintptr_t>(real), static_cast<std::uint16_t>(Sensor_Matrix + i * 4));
            const auto watch = coop::tilt::Sensor(now);
            const bool senses = real != nullptr && watch != coop::tilt::SensorWatch::State::Missing && coop::tilt::IsRotation(measured);
            if (!coop::tilt::IsRotation(grip)) {   /* bij het vastpakken stonden er alleen nullen ; het spel vergelijkt hier straks mee */
                grip = senses ? measured : Matrix {};
                for (std::uint16_t i = 0; i < 9; i++)
                    *reinterpret_cast<float*>(action + Action_Grip + i * 4) = grip.m[i];
            }
            const Lean lean = coop::tilt::Toward({ stick.m_Right + static_cast<float>(s_LeanRight.load(std::memory_order_relaxed)) / Units,
                stick.m_Forward + static_cast<float>(s_LeanForward.load(std::memory_order_relaxed)) / Units, static_cast<float>(s_LeanSpin.load(std::memory_order_relaxed)) / Units }, s_Kind);
            static int s_Logs = 0;
            static std::uint64_t s_LogMs = 0;
            if ((fresh || now - s_LogMs > 1000) && s_Logs < 300) {
                s_Logs++;
                s_LogMs = now;
                const float up = Clamp(At(action, Action_Board + 16), -1.0f, 1.0f);
                Logging.Log("[botw-coop] kantelen : %s%s (gevraagd %.1f opzij, %.1f naar voren, %.1f rond ; staat nu %.1f graden scheef ; sensor %s%s)",
                    coop::tilt::Names[static_cast<int>(s_Kind)], fresh ? " net vastgepakt" : "", static_cast<double>(lean.m_Right), static_cast<double>(lean.m_Forward),
                    static_cast<double>(lean.m_Spin), static_cast<double>(std::acos(up) * 57.29578f), senses ? "doet mee" : "ontbreekt", mouse ? ", muis" : "");
            }
            if (!mouse && senses && coop::tilt::Still(lean))
                return real;   /* een echte sensor en niemand aan de stick : precies het spel zelf */
            const Matrix sensor = coop::tilt::SensorWith(lean, s_X, s_Z, board, link, grip, mouse || !senses ? grip : measured);
            for (const float v : sensor.m)
                if (!std::isfinite(v))
                    return real;
            /* Het spel leest hier alleen de negen getallen uit, meteen hierna. */
            alignas(16) static std::uint8_t s_Sensor[0xa0] = {};
            std::memcpy(s_Sensor + Sensor_Matrix, sensor.m, sizeof(sensor.m));
            return s_Sensor;
        }

        /*
         * De kaart (scherm AppMap, 1.9.0). 0xdf9f9c schuift hem elk beeld met de linkerstick (+0x369c, +0x36a0, net daarvoor gelezen in 0xdf9a9c) en
         * let zelf op de randen. Blijft de stick daarna nul, dan zet 0xdfa0a0 het midden op het icoon onder de aanwijzer.
         */
        constexpr std::uintptr_t MapPan = 0xdf9f9c, MapPanSpeed = 0xd8c3ac, MapFrame = 0x59c788, MapFrameSlot = 0x1d66318, MapManager = 0x1e17ef8;
        constexpr std::uintptr_t Map_Stick = 0x369c;

#ifdef COOP_TEST_KIT
        void TellMap(std::uint64_t now);
#endif

        HOOK_DEFINE_TRAMPOLINE(MapPanHook) {
            static void Callback(std::uintptr_t self) {
                using namespace coop::mouse;
                const std::uint64_t now = coop::clock::NowMs();
                s_PanAskedMs.store(now, std::memory_order_relaxed);
                if (s_Mouse.load(std::memory_order_relaxed)) {
                    static std::uint64_t s_MovedMs = 0;
                    const float x = static_cast<float>(s_PanX.exchange(0, std::memory_order_relaxed)) / PanUnits;
                    const float y = static_cast<float>(s_PanY.exchange(0, std::memory_order_relaxed)) / PanUnits;
                    auto* const stick = reinterpret_cast<float*>(self + Map_Stick);
                    const auto manager = *reinterpret_cast<const std::uintptr_t*>(s_Base + MapManager);
                    const auto slot = *reinterpret_cast<const std::uintptr_t*>(s_Base + MapFrameSlot);
                    const auto timer = slot != 0 ? *reinterpret_cast<const std::uintptr_t*>(slot) : 0;
                    if ((x != 0.0f || y != 0.0f) && manager != 0 && timer != 0) {
                        const float step = reinterpret_cast<float (*)(std::uintptr_t)>(s_Base + MapPanSpeed)(manager)
                            * reinterpret_cast<float (*)(std::uintptr_t)>(s_Base + MapFrame)(timer);
                        stick[0] += PanStick(x, step);   /* erbij : de toetsen of een echte stick blijven werken */
                        stick[1] += PanStick(y, step);
                        s_MovedMs = now;
                    }
                    if (stick[0] == 0.0f && stick[1] == 0.0f && now - s_MovedMs < PanRestMs)
                        stick[0] = RestPan;
                }
                Orig(self);
#ifdef COOP_TEST_KIT
                TellMap(now);
#endif
            }
        };

#ifdef COOP_TEST_KIT
        /* Voor de proef : het midden van de kaart (+0x3868) en de zoom (+0x878), zodra ze even stilstaan. */
        void TellMap(std::uint64_t now) {
            const auto manager = *reinterpret_cast<const std::uintptr_t*>(s_Base + MapManager);
            if (manager == 0)
                return;
            static float s_Was[3] = {}, s_ToldAt[3] = {};
            static std::uint64_t s_Since = 0;
            const float is[3] = { At(manager, 0x3868), At(manager, 0x386c), At(manager, 0x878) };
            if (std::memcmp(is, s_Was, sizeof(is)) != 0) {
                std::memcpy(s_Was, is, sizeof(is));
                s_Since = now;
            } else if (now - s_Since > 200 && std::memcmp(is, s_ToldAt, sizeof(is)) != 0) {
                std::memcpy(s_ToldAt, is, sizeof(is));
                Logging.Log("[botw-coop] muis (test) : kaart op %.0f %.0f zoom %.3f", static_cast<double>(is[0]), static_cast<double>(is[1]), static_cast<double>(is[2]));
            }
        }
#endif

        void InstallSensor() {
            const auto distance = static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(&coop_mouse_sensor)) - static_cast<std::int64_t>(s_Base + SensorSite);
            if (*reinterpret_cast<const std::uint32_t*>(s_Base + SensorSite) != BranchLink(static_cast<std::int64_t>(Sensor) - static_cast<std::int64_t>(SensorSite))
                || distance >= 0x8000000 || distance < -0x8000000) {
                Logging.Log("[botw-coop] kantelen : puzzels niet verlegd (afstand %ld)", static_cast<long>(distance));
                return;
            }
            exl::patch::CodePatcher patcher(SensorSite);
            patcher.Write<std::uint32_t>(BranchLink(distance));
            Logging.Log("[botw-coop] kantelen : puzzels klaar voor de stick en de muis");
        }

    }

    void Install() {
        s_Base = exl::util::GetMainModuleInfo().m_Total.m_Start;
        InstallSensor();
        MapPanHook::InstallAtOffset(MapPan);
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

    void Store(const coop::mouse::Sample& sample) {
        s_Asked.store(sample.m_Situations, std::memory_order_relaxed);
        s_Latest.Store({ sample, coop::clock::NowMs() });
    }
    coop::situation::Kind Situation() { return s_Situation.load(std::memory_order_relaxed); }
    coop::situation::Kind Under() { return s_Under.load(std::memory_order_relaxed); }
    int SituationToTell(bool first) {
        static coop::situation::Tell s_Tell;
        if (first)
            s_Tell.Fresh();
        return s_Tell.Step(s_Asked.load(std::memory_order_relaxed), Situation());
    }
    void Lost() {
        s_Latest.Store({});
        s_Keys.Store({});
        s_Asked.store(false, std::memory_order_relaxed);
    }
    void StoreKeys(const coop::mouse::Keys& keys) {
        static coop::mouse::Keys s_Said;   /* de launcher herhaalt het elke seconde ; alleen iets nieuws in het logboek */
        s_Keys.Store(keys);
        if (std::strcmp(s_Said.m_Yes, keys.m_Yes) == 0 && std::strcmp(s_Said.m_No, keys.m_No) == 0)
            return;
        s_Said = keys;
        Logging.Log("[botw-coop] muis : toetsen bij vasthouden, ja \"%s\", nee \"%s\"", keys.m_Yes, keys.m_No);
    }

    int TakeBowPlaces() { return s_BowPlaces.exchange(0, std::memory_order_relaxed); }
    bool MouseActive() { return s_Mouse.load(std::memory_order_relaxed); }
    bool WhistleHeld() { return s_Whistle.load(std::memory_order_relaxed); }

    coop::mouse::Screen InView() { return s_InView.load(std::memory_order_relaxed); }

    bool ReadKeys(coop::mouse::Keys& out) {
        if (coop::config::g_MousePort.load(std::memory_order_relaxed) == 0)
            return false;
        while (!s_Keys.TryLoad(out)) {}   /* hij wordt bijna nooit geschreven */
        return out.m_Yes[0] != '\0' || out.m_No[0] != '\0';
    }
    bool KeyText(char* out, std::size_t cap, int max, coop::mouse::Ask ask) {
        coop::mouse::Keys keys;
        return ReadKeys(keys) && coop::mouse::KeyText(out, cap, max, ask, keys, coop::config::g_English);
    }
    bool KeyQuestion(char* out, std::size_t cap, int max, const char* question, coop::mouse::Ask ask) {
        coop::mouse::Keys keys;
        return ReadKeys(keys) && coop::mouse::KeyQuestion(out, cap, max, question, ask, keys, coop::config::g_English);
    }

    bool Read(std::uint64_t buttons, Output& out) {
        static coop::mouse::Player s_Player;
        static coop::mouse::BowPick s_Pick;
        static coop::mouse::Sample s_Seen;
        static bool s_Active = false;
        static std::uint64_t s_LastUs = 0;
        static Output s_Out;
        if (coop::config::g_MousePort.load(std::memory_order_relaxed) == 0) {
            s_Mouse.store(false, std::memory_order_relaxed);
            s_Whistle.store(false, std::memory_order_relaxed);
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
            s_Whistle.store(false, std::memory_order_relaxed);
            s_BowPlaces.store(0, std::memory_order_relaxed);
            s_Pick = {};
            ClearTurn();
            s_Player.Reset();
            ResetMenu();
            s_InView.store(coop::mouse::Screen::None, std::memory_order_relaxed);
            s_Out = {};
            /* Muis los (Alt) : de launcher stuurt geen toetsen, dus de gewone van Ryujinx. De situatie zelf blijft gemeld, voor het overzicht. */
            LookAgain(latest.m_Ms != 0 && now <= latest.m_Ms + StaleMs && s.m_Situations, coop::game::PauseReasons() == 0 && !Talking());
            s_Layout.Step(coop::situation::Kind::Normal, buttons);
            s_Out.m_Dead = s_Layout.Dead();
            out = s_Out;
            return s_Out.m_Dead != 0;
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

        const bool menu = (coop::game::PauseReasons() & coop::game::PauseMenu) != 0;
        static auto s_Screen = coop::mouse::Screen::None;
        static std::uint64_t s_ScreenMs = 0;
        const auto screen = s_Watch.Step(now, menu, menu && LargeMap(), !menu && (Talking() || Choosing()), s_Player.BarOpen());
        std::uint64_t given = s_Clicks.Step(now, screen, s.m_Buttons, s.m_Mouse);
        const auto situation = LookAgain(s.m_Situations, screen == coop::mouse::Screen::None);
        const bool own = situation != coop::situation::Kind::Normal && s.m_Situation == static_cast<int>(situation);
        if (own)
            buttons &= ~(coop::situation::Buttons | coop::situation::StickL | coop::situation::StickR);
        else if (s.m_Situation != 0)
            given = 0;   /* nog de knoppen van de vorige situatie : heel even alleen Ryujinx */
        s_Layout.Step(own ? situation : coop::situation::Kind::Normal, buttons | given);
        given &= ~s_Layout.Dead();
        buttons &= ~s_Layout.Dead();
        coop::mouse::Slide::Out slide;
        s_Out.m_StickLX = s_Out.m_StickLY = 0;
        if (screen != s_Screen) {
            s_Slide.Open(now);
            s_Category.Reset();
            ClearPan();
            s_ScreenMs = now;
        }
        s_Screen = screen;
        s_InView.store(screen, std::memory_order_relaxed);
        int category = 0;
        if (screen == coop::mouse::Screen::Map && coop::mouse::MapSlides(now, s_ScreenMs, s_PanAskedMs.load(std::memory_order_relaxed))) {
            /* De kaart schuift hij zelf (MapPanHook) ; het wiel blijft zoomen (Player::Step). */
            if (now >= s_ScreenMs + coop::mouse::Slide::CalmMs)
                AddPan(dx, dy, s.m_Tuning.m_Speed);
            dx = dy = 0;
        } else if (screen != coop::mouse::Screen::None) {
            constexpr std::uint64_t BagMs = 250;   /* het spel tekent de tas elk beeld */
            const bool bag = screen == coop::mouse::Screen::Menu && now < coop::menu_give::g_BagMs.load(std::memory_order_relaxed) + BagMs;
            if (bag) {
                category = s_Category.Step(now, wheel);
                wheel = 0;
            } else {
                s_Category.Reset();
            }
            ClearPan();
            slide = s_Slide.Step(now, dx, dy, wheel, s.m_Tuning.m_Speed);
            s_Out.m_StickLX = slide.m_X * 32767;
            s_Out.m_StickLY = slide.m_Y * 32767;
            dx = dy = wheel = 0;
        }
        TellMenu(screen, slide);

        std::uint64_t all = buttons | given;
        s_Whistle.store(s.m_Whistle, std::memory_order_relaxed);
        if (const int places = s_Pick.Step(s.m_Bow && !menu, wheel, dx); places != 0)
            s_BowPlaces.fetch_add(places, std::memory_order_relaxed);
        if (s.m_Bow && !menu) {   /* de muis is van de bogen (mouse_moves.cpp) : geen camera, en geen balk van het spel */
            all &= ~coop::mouse::CrossBars;
            dx = dy = wheel = 0;
        }
        static coop::situation::Reach s_Reach;
        if (situation == coop::situation::Kind::Magnesis) {   /* het kruis en het wiel zijn hier verder weg en dichterbij, geen keuzebalk */
            given |= s_Reach.Step(now, wheel);
            all &= ~coop::mouse::CrossBars;
            wheel = 0;
        } else {
            s_Reach.Reset();
        }
        const std::uint64_t wanted = s_Player.Wanted(all, wheel, menu);
        auto r = s_Player.Step(now, dt, all, dx, dy, wheel, menu, wanted == 0 || Filled(wanted, (all & coop::mouse::ButtonZR) != 0), s.m_Tuning);
        if (category != 0) {
            r.m_X = static_cast<float>(category);
            r.m_Stick = true;
        }
        if (r.m_Camera)
            AddTurn(now, r.m_Turn);
        else
            ClearTurn();
        if (r.m_Stick)
            s_OursMs.store(now, std::memory_order_relaxed);
        s_Out.m_Buttons = given | r.m_Buttons | (r.m_Stick ? coop::mouse::StickBits(r.m_X, r.m_Y) : 0);
        s_Out.m_Stick = r.m_Stick;
        s_Out.m_Own = own;
        s_Out.m_Sticks = s.m_Sticks;
        s_Out.m_Dead = s_Layout.Dead();
        s_Out.m_StickRX = static_cast<int>(coop::mouse::Clamp(r.m_X, -1.0f, 1.0f) * 32767.0f);
        s_Out.m_StickRY = static_cast<int>(coop::mouse::Clamp(r.m_Y, -1.0f, 1.0f) * 32767.0f);
        out = s_Out;
        return true;
    }

}

void* coop_mouse_sensor_c(std::uintptr_t action) { return coop::mouse_input::SensorFor(action); }
void coop_mouse_camera_c(float* stick, std::uintptr_t x19, std::uintptr_t x20, std::uintptr_t back) { coop::mouse_input::CameraStickFor(stick, x19, x20, back); }
