#include "key_command.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>
#include <bit>
#include <cstring>

namespace coop::key_command {

    namespace rules = coop::icon_rules;

    namespace {

        /*
         * Adressen in main van BotW 1.9.0, gelezen in dumps/main_1.9.0.bin op 2026-12-27 (nog niet in het spel gezien).
         *
         * Scherm DoCommand_00 : vtable main+0x1cedd80, vak +0xc8 elk beeld = 0xe0fc90. De actie die nu te zien is op +0x3678, -1 : geen ;
         *   0xe0fe50(actie) geeft zijn knop : 0 A, 1 B, 2 X, 3 Y, 4 L, 5 X, 6 B, 7 A (tabel main+0x1dab0a8). Er is er altijd maar een te zien.
         * Onderdeel PaDoCommandA_00 (en B, X, Y) : 0xf6f830(scherm, "Pa_A_00") geeft zijn layout, bovenste vlak +0x18.
         *   N_Btn : grote knop met zijn tekst. P_Base : de drie andere rondjes, gedraaid. T_A, T_B, T_X, T_Y : hun lettertjes.
         *   De animaties (Loop, Decide, Attention) veranderen alleen de schaal van N_Loop_00, kleuren en N_Attention_00.
         * Vlak : plaats +0x30, draaiing om z +0x44 (graden), schaal +0x48, zichtbaar +0x58 bit 0, opnieuw rekenen bit 4, ijkpunt +0x5b
         *   (bit 0-1 : 0 midden, 1 links, 2 rechts). Tekstvak : tekst +0xe0, vlaggen +0x11c (bit 2 : letters opnieuw zetten, zoals
         *   0x31c2c doet), ligging +0x11e (idem als het ijkpunt).
         */
        constexpr std::uintptr_t ScreenVtable = 0x1cedd80, ScreenCalc = 0xe0fc90, SlotCalc = 0xc8;
        constexpr std::uintptr_t ButtonOf = 0xe0fe50, FindPart = 0xf6f830, SetText = 0xf67384, TextBoxVtable = 0x1d0e878;

        struct Part {
            const char* m_Part;
            const char* m_Button;
            const char* m_Base;
            const char* m_Window;
            const char* m_Guide;
            const char* m_Shadow;
            float m_Turn;                 /* P_Base van zichzelf */
            struct {
                const char* m_Name;
                char m_Place;
            } m_Letters[3];
        };
        /* Volgorde van Names en van Diamond : A, B, X, Y. */
        constexpr Part Parts[4] = {
            { "Pa_A_00", "N_BtnA_00", "P_Base_00", "W_BaseA_00", "T_GuideA_01", "P_CaptureUse00_00", 0.0f, { { "T_B_00", 'd' }, { "T_Y_00", 'l' }, { "T_X_00", 'u' } } },
            { "Pa_B_00", "N_BtnB_00", "P_BaseB_00", "W_BaseB_00", "T_GuideB_01", "P_CaptureUse_02", 0.0f, { { "T_Y_00", 'l' }, { "T_X_00", 'u' }, { "T_A_01", 'r' } } },
            { "Pa_X_00", "N_BtnX_00", "P_BaseX_00", "W_BaseX_00", "T_GuideX_01", "P_CaptureUse_02", 180.0f, { { "T_Y_00", 'l' }, { "T_B_00", 'd' }, { "T_A_00", 'r' } } },
            { "Pa_Y_00", "N_BtnX_00", "P_BaseY_00", "W_BaseY_00", "T_GuideY_01", "P_CaptureUse_02", 180.0f, { { "T_X_00", 'u' }, { "T_B_00", 'd' }, { "T_A_00", 'r' } } },
        };
        constexpr char Homes[4] = { 'r', 'd', 'u', 'l' };
        /* Op r, d, u en l : de grote knop, een lettertje, en de hoek. */
        constexpr float ButtonAt[4][2] = { { 26.0f, 0.0f }, { 0.0f, -26.0f }, { 0.0f, 26.0f }, { -26.0f, 0.0f } };
        constexpr float LetterAt[4][2] = { { 26.25f, 0.75f }, { 1.0f, -26.0f }, { 0.75f, 26.0f }, { -25.5f, -0.25f } };
        constexpr float Angle[4] = { 0.0f, 270.0f, 90.0f, 180.0f };

        std::atomic<std::uint64_t> s_Want { std::bit_cast<std::uint64_t>(rules::Diamond {}) };
        std::atomic<bool> s_Used { false };

        std::uintptr_t Base() { return exl::util::GetMainModuleInfo().m_Total.m_Start; }
        bool Plausible(std::uintptr_t p) { return p >= 0x10000 && (p & 7) == 0 && p < (1ull << 48); }

        template <typename T>
        T Read(std::uintptr_t address) { return *reinterpret_cast<const T*>(address); }
        template <typename T>
        void Write(std::uintptr_t address, T value) { *reinterpret_cast<T*>(address) = value; }
        template <typename R, typename... Args>
        R Call(std::uintptr_t function, Args... args) { return reinterpret_cast<R (*)(Args...)>(Base() + function)(args...); }

        std::uintptr_t FindPane(std::uintptr_t root, const char* name) {
            const auto find = Read<std::uintptr_t>(Read<std::uintptr_t>(root) + 0x60);
            const auto pane = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t, const char*, bool)>(find)(root, name, true);
            return Plausible(pane) ? pane : 0;
        }

        void Put(std::uintptr_t pane, std::uintptr_t field, float value) {
            if (Read<float>(pane + field) == value)
                return;
            Write<float>(pane + field, value);
            Write<std::uint8_t>(pane + 0x58, Read<std::uint8_t>(pane + 0x58) | 0x10);
        }

        void Move(std::uintptr_t pane, const float (&at)[2]) {
            Put(pane, 0x30, at[0]);
            Put(pane, 0x34, at[1]);
        }

        void Show(std::uintptr_t pane, bool visible) {
            const auto flags = Read<std::uint8_t>(pane + 0x58);
            if (((flags & 1) != 0) != visible)
                Write<std::uint8_t>(pane + 0x58, static_cast<std::uint8_t>(flags ^ 1));
        }

        bool IsText(std::uintptr_t pane) { return Read<std::uintptr_t>(pane) == Base() + TextBoxVtable; }

        void Letter(std::uintptr_t box, char16_t letter) {
            const auto text = Read<std::uintptr_t>(box + 0xe0);
            if (!Plausible(text) || Read<std::uint16_t>(box + 0x118) < 1 || (Read<std::uint16_t>(box + 0x11a) == 1 && Read<char16_t>(text) == letter))
                return;
            const char16_t wide[2] = { letter, 0 };
            const struct {
                const char16_t* m_Text;
                std::int32_t m_Length;
            } string { wide, 1 };
            Call<void>(SetText, box, static_cast<const void*>(&string), std::uintptr_t { 0 });
        }

        /* De tekst staat rechts van de knop, en links als hij op de plek van Y zit (anders loopt hij over de andere rondjes). */
        void Side(std::uintptr_t window, std::uintptr_t guide, bool left) {
            Put(window, 0x30, left ? 33.0f : -33.0f);
            Put(window, 0x48, left ? -1.0f : 1.0f);
            const std::uint8_t side = left ? 2 : 1;
            Put(guide, 0x30, left ? -23.0f : 21.0f);
            if (const auto have = Read<std::uint8_t>(guide + 0x5b); (have & 3) != side) {
                Write<std::uint8_t>(guide + 0x5b, static_cast<std::uint8_t>((have & ~3) | side));
                Write<std::uint8_t>(guide + 0x58, Read<std::uint8_t>(guide + 0x58) | 0x10);
            }
            if (const auto have = Read<std::uint8_t>(guide + 0x11e); (have & 3) != side) {
                Write<std::uint8_t>(guide + 0x11e, static_cast<std::uint8_t>((have & ~3) | side));
                Write<std::uint8_t>(guide + 0x11c, Read<std::uint8_t>(guide + 0x11c) | 4);
            }
        }

        void Follow(std::uintptr_t screen) {
            const auto command = Read<std::int32_t>(screen + 0x3678);
            if (command < 0)
                return;
            constexpr std::int8_t Buttons[] = { 0, 1, 2, 3, -1, 2, 1, 0 };
            const auto button = Call<std::uint32_t>(ButtonOf, command);
            const int slot = button < 8 ? Buttons[button] : 0;   /* het spel neemt bij iets onbekends ook de eerste */
            if (slot < 0)
                return;
            const Part& part = Parts[slot];
            const auto layout = Call<std::uintptr_t>(FindPart, screen, part.m_Part);
            const auto root = Plausible(layout) ? Read<std::uintptr_t>(layout + 0x18) : 0;
            if (!Plausible(root))
                return;
            /* Eerst alles vinden : liever niets dan half. */
            const auto big = FindPane(root, part.m_Button), base = FindPane(root, part.m_Base), window = FindPane(root, part.m_Window),
                guide = FindPane(root, part.m_Guide), shadow = FindPane(root, part.m_Shadow);
            std::uintptr_t letters[3] = {};
            bool all = big != 0 && base != 0 && window != 0 && guide != 0 && shadow != 0 && IsText(guide);
            for (int i = 0; i < 3 && all; i++) {
                letters[i] = FindPane(root, part.m_Letters[i].m_Name);
                all = letters[i] != 0 && IsText(letters[i]);
            }
            static bool s_Told[4] = {};
            if (!s_Told[slot]) {
                s_Told[slot] = true;
                Logging.Log("[botw-coop] knopplaatjes : actie met %s %s", part.m_Part, all ? "herkend" : "ziet er anders uit, blijft zoals hij is");
            }
            if (!all)
                return;

            const auto want = std::bit_cast<rules::Diamond>(s_Want.load(std::memory_order_acquire));
            const int home = rules::PlaceIndex(Homes[slot]), place = rules::PlaceIndex(want.m_Places[slot]), at = place >= 0 ? place : home;
            Move(big, ButtonAt[at]);
            Side(window, guide, Homes[at] == 'l');
            Show(shadow, (Homes[at] == 'l') == (Homes[slot] == 'l'));   /* de schaduw is een foto van de knop met de tekst aan zijn eigen kant */
            Show(base, place >= 0);
            const float turn = part.m_Turn + Angle[at] - Angle[home];
            Put(base, 0x44, turn >= 360.0f ? turn - 360.0f : turn < 0.0f ? turn + 360.0f : turn);
            for (int i = 0; i < 3; i++) {
                int to = rules::PlaceIndex(part.m_Letters[i].m_Place);
                if (to == at)
                    to = home;   /* daar staat nu de grote knop */
                const char letter = want.m_Letters[to];
                Show(letters[i], place >= 0 && letter != '\0');
                Move(letters[i], LetterAt[to]);
                if (letter != '\0')
                    Letter(letters[i], rules::WideOf(letter));
            }
            /* Het oplichten bij A staat los van de knop. */
            if (const auto flash = slot == 0 ? FindPane(root, "N_Attention_00") : 0; flash != 0)
                Move(flash, { ButtonAt[at][0] - ButtonAt[home][0], ButtonAt[at][1] - ButtonAt[home][1] });
        }

        std::uintptr_t Calc(std::uintptr_t screen) {
            const auto result = Call<std::uintptr_t>(ScreenCalc, screen);
            if (s_Used.load(std::memory_order_acquire))
                Follow(screen);
            return result;
        }

    }

    void Set(const rules::Diamond& diamond) {
        s_Want.store(std::bit_cast<std::uint64_t>(diamond), std::memory_order_release);
        if (!(diamond == rules::Diamond {}))
            s_Used.store(true, std::memory_order_release);
    }

    void Install() {
        const auto slot = Base() + ScreenVtable + SlotCalc;
        MemoryInfo info {};
        u32 page = 0;
        if (R_FAILED(svcQueryMemory(&info, &page, slot)) || (info.perm & Perm_Rw) != Perm_Rw || Read<std::uintptr_t>(slot) != Base() + ScreenCalc) {
            Logging.Log("[botw-coop] knopplaatjes : vtable main+0x%lx niet zoals verwacht (rechten %u) : de knop blijft op zijn plek", ScreenVtable,
                static_cast<unsigned>(info.perm));
            return;
        }
        __atomic_store_n(reinterpret_cast<std::uintptr_t*>(slot), reinterpret_cast<std::uintptr_t>(&Calc), __ATOMIC_RELEASE);
        Logging.Log("[botw-coop] knopplaatjes : vak van vtable main+0x%lx overgenomen (0 haken)", ScreenVtable);
    }

}
