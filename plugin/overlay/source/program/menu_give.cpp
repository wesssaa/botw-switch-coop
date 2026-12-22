#include "menu_give.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "net_probe.hpp"
#include "session.hpp"
#include "transfers.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <cstdint>
#include <cstdio>
#include <cstring>

using coop::config::Tr;

namespace coop::menu_give {

    namespace {

        /*
         * Adressen in main van BotW 1.9.0, gelezen in dumps/main_1.9.0.bin op 2026-12-22 (nog niet in het spel gezien).
         *
         * Inventarisscherm (vtable 0x1cf9ad8) : update = vfunc +0x300 = 0xe399f4 (draad van het menu).
         *   +0x178 toestand (0x14039bc geeft de huidige ; 0x1e2f148 = wachten op een knop, zo vergelijkt 0xe39bfc hem),
         *   +0x3628 PauseMenuDataMgr, +0x3648 aangewezen PouchItem, +0x3650 zijn vak (0 = geen), +0x3658 Link houdt
         *   materialen vast, +0x365a scherm gaat dicht, +0x363c aantal pagina's, +0x365c pagina, +0x368c pagina schuift,
         *   +0x3a30 welk van de 3 paginadelen.
         *   0xe3ce58(scherm) : wat X tijdens het vasthouden doet, alles terug in de tas en de pagina's opnieuw.
         *   0xe3c424(scherm, deel, pagina) : een pagina opnieuw vullen, tussen 0xe8a4a0() en 0xe8a4b0() (zoals 0xe3ce58).
         *   Knoppen die het scherm leest (0xe39c98) : A B X Y, linker stick indrukken, L/ZL, R/ZR ; rechter stick indrukken niet.
         * Keuzemenu = SystemWindow (vtable 0x1cfffe0) : openen = vfunc +0x4e0 = 0xe572d4(venster, soort, ?, PouchItem) ;
         *   gekozen = 0xe59948(venster, knop), knop-id op +0x44. Knoppen Pa_Btn_00..03 (id 0x5c..0x5f, 00 = annuleren) op
         *   +0x36a8 + 8 n, tekstlayouts op +0x3670 + 8 n (vak T_Btn_00), animatie "Type" op +0x3628 : beeld 4 + aantal - 1.
         *   Soort 2/3 = materiaal/eten, 4 = uitrusten. Het spel gebruikt hoogstens 3 knoppen en leidt uit "is knop 02 zichtbaar"
         *   (+0x3a bit 4) af wat knop 01 betekent : staat onze regel op 02, dan verbergen we hem weer voor het spel kiest.
         */
        constexpr std::uintptr_t ScreenVtable = 0x1cf9ad8, ScreenUpdate = 0xe399f4;
        constexpr std::uintptr_t CarryEnd = 0xe3ce58, FillPage = 0xe3c424, FillBegin = 0xe8a4a0, FillEnd = 0xe8a4b0;
        constexpr std::uintptr_t CurrentState = 0x14039bc, StateIdle = 0x1e2f148;
        constexpr std::uintptr_t MgrGrabbed = 0x444a0;
        constexpr std::uintptr_t WindowVtable = 0x1cfffe0, WindowOpen = 0xe572d4, WindowDecide = 0xe59948;
        constexpr std::uintptr_t SetPaneText = 0xf61770;
        constexpr std::uint32_t CancelButtonId = 0x5c;
        constexpr int HeldMax = 5;
        constexpr int ArrowStep = 5;

        std::uintptr_t Base() {
            return exl::util::GetMainModuleInfo().m_Total.m_Start;
        }

        bool Plausible(std::uintptr_t p) {
            return p >= 0x10000 && (p & 7) == 0 && p < (1ull << 48);
        }

        template <typename T>
        T Read(std::uintptr_t address) {
            return *reinterpret_cast<const T*>(address);
        }

        template <typename... Args>
        void Virtual(std::uintptr_t object, std::uintptr_t slot, Args... args) {
            reinterpret_cast<void (*)(std::uintptr_t, Args...)>(Read<std::uintptr_t>(Read<std::uintptr_t>(object) + slot))(object, args...);
        }

        bool HasVtable(std::uintptr_t object, std::uintptr_t vtable, const char* what, bool& warned) {
            if (Read<std::uintptr_t>(object) == Base() + vtable)
                return true;
            if (!warned) {
                warned = true;
                Logging.Log("[botw-coop] geven in het menu : onverwachte vtable main+0x%lx bij %s : niets gedaan",
                    Read<std::uintptr_t>(object) - Base(), what);
            }
            return false;
        }

        bool HasPartner() {
            return coop::session::g_Remote.Id() != 0;
        }

        /* ---- Inventarisscherm ---- */

        /* Het scherm wacht op een knop en er schuift niets : dan doet het spel zelf ook CarryEnd en sorteren. */
        bool IsIdle(std::uintptr_t self) {
            using IndexFn = int (*)(const std::uintptr_t*);
            if (Read<std::uint8_t>(self + 0x365a) != 0 || Read<std::int32_t>(self + 0x368c) != 0)
                return false;
            const auto* current = reinterpret_cast<const std::uintptr_t* (*)(std::uintptr_t)>(Base() + CurrentState)(self + 0x178);
            const auto* idle = reinterpret_cast<const std::uintptr_t*>(Base() + StateIdle);
            if (current == nullptr || *current == 0 || *idle == 0)
                return false;
            return reinterpret_cast<IndexFn>(Read<std::uintptr_t>(*current + 0x10))(current)
                   == reinterpret_cast<IndexFn>(Read<std::uintptr_t>(*idle + 0x10))(idle);
        }

        void RefreshPages(std::uintptr_t self) {
            const int page = Read<std::int32_t>(self + 0x365c), pages = Read<std::int32_t>(self + 0x363c);
            const int part = Read<std::int8_t>(self + 0x3a30);
            reinterpret_cast<void (*)()>(Base() + FillBegin)();
            for (int d = -1; d <= 1; d++)
                if (page + d >= 0 && page + d < pages)
                    reinterpret_cast<void (*)(std::uintptr_t, int, int)>(Base() + FillPage)(self, (part + d + 3) % 3, page + d);
            reinterpret_cast<void (*)()>(Base() + FillEnd)();
        }

        void Push(const coop::game::PouchEntry& item, int count, bool now) {
            coop::transfers::MenuPick pick;
            pick.m_Item = item;
            pick.m_Count = count;
            pick.m_Now = now;
            if (!coop::transfers::PushMenuPick(pick))
                Logging.Log("[botw-coop] geven in het menu : wachtrij vol, %s niet aangeboden", item.m_Name);
        }

        /* Wat Link vasthoudt : eerst terug in de tas (zoals X), dan samen aanbieden. */
        bool GiveHeld(std::uintptr_t self) {
            const auto mgr = Read<std::uintptr_t>(self + 0x3628);
            if (Read<std::uint8_t>(self + 0x3658) == 0 || !Plausible(mgr))
                return false;
            std::uintptr_t items[HeldMax] = {};
            int counts[HeldMax] = {}, kinds = 0;
            for (int i = 0; i < HeldMax; i++) {
                const auto item = Read<std::uintptr_t>(mgr + MgrGrabbed + i * 0x10);
                if (!Plausible(item))
                    continue;
                int k = 0;
                while (k < kinds && items[k] != item)
                    k++;
                if (k == kinds)
                    items[kinds++] = item;
                counts[k]++;
            }
            if (kinds == 0)
                return false;
            reinterpret_cast<void (*)(std::uintptr_t)>(Base() + CarryEnd)(self);
            Logging.Log("[botw-coop] geven in het menu : %d soort(en) uit Links handen terug in de tas en aangeboden", kinds);
            for (int k = 0; k < kinds; k++) {
                coop::game::PouchEntry entry;
                if (coop::game::ReadPouchItem(items[k], entry))
                    Push(entry, counts[k], k == kinds - 1);
            }
            return true;
        }

        void GivePointed(std::uintptr_t self) {
            const auto item = Read<std::int32_t>(self + 0x3650) != 0 ? Read<std::uintptr_t>(self + 0x3648) : 0;
            coop::game::PouchEntry entry;
            if (!Plausible(item) || !coop::game::ReadPouchItem(item, entry))
                entry = {};  /* transfers.cpp zegt dan dat er eerst iets aangewezen moet worden */
            Push(entry, entry.m_Type == 2 ? ArrowStep : 1, false);
        }

        bool s_ScreenWarned = false;

        HOOK_DEFINE_TRAMPOLINE(ScreenUpdateHook) {
            static void Callback(std::uintptr_t self) {
                Orig(self);
                if (!HasVtable(self, ScreenVtable, "het inventarisscherm", s_ScreenWarned))
                    return;
                coop::transfers::g_InventoryMs.store(coop::clock::NowMs(), std::memory_order_relaxed);
                const bool give = coop::transfers::TakePadGive();  /* ook ophalen als het nu niet kan : niet later alsnog geven */
                if (!IsIdle(self))
                    return;
                if (give && HasPartner() && !GiveHeld(self))
                    GivePointed(self);
                if (coop::transfers::g_InventoryChanged.exchange(false, std::memory_order_acquire))
                    RefreshPages(self);
            }
        };

        /* ---- Extra regel in het keuzemenu ---- */

        std::uintptr_t s_Window = 0;   /* venster met onze regel ; 0 = geen */
        int s_Button = 0;              /* 2 of 3 : Pa_Btn_02 of Pa_Btn_03 */
        std::uintptr_t s_WindowItem = 0;
        bool s_WindowWarned = false;

        std::uintptr_t Button(std::uintptr_t window, int n) {
            return Read<std::uintptr_t>(window + 0x36a8 + 8 * n);
        }

        bool IsVisible(std::uintptr_t button) {
            return (Read<std::uint16_t>(button + 0x3a) & (1u << 4)) != 0;
        }

        void SetVisible(std::uintptr_t button, bool visible) {
            Virtual<bool>(button, 0x60, visible);
        }

        /* UTF-8 -> UTF-16 (alleen het basisvlak : bijnamen en vaste tekst). */
        int ToUtf16(const char* in, char16_t* out, int cap) {
            int n = 0;
            while (*in != '\0' && n < cap - 1) {
                const auto c = static_cast<unsigned char>(*in++);
                const int more = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : 3;
                std::uint32_t code = more == 0 ? c : c & (0x3fu >> more);
                for (int i = 0; i < more && (static_cast<unsigned char>(*in) & 0xc0) == 0x80; i++)
                    code = code << 6 | (static_cast<unsigned char>(*in++) & 0x3fu);
                out[n++] = code < 0x10000 ? static_cast<char16_t>(code) : u'?';
            }
            out[n] = u'\0';
            return n;
        }

        /* De knop is smal (ongeveer 16 tekens) : lange bijnaam zonder "geven", en zo nodig afgekapt. */
        int ButtonLabel(char16_t (&out)[24]) {
            const auto name = coop::net_probe::Name(coop::session::g_Remote.Id());
            char16_t name16[24];
            const int length = ToUtf16(name.c, name16, 13);
            char text[64], shown[40];
            std::snprintf(shown, sizeof(shown), "%s", name.c);
            if (length <= 8) {
                std::snprintf(text, sizeof(text), Tr("Aan %s geven", "Give to %s"), shown);
                return ToUtf16(text, out, 24);
            }
            const int n = ToUtf16(Tr("Aan ", "To "), out, 24);
            std::memcpy(out + n, name16, (length + 1) * sizeof(char16_t));
            return n + length;
        }

        void AddLine(std::uintptr_t window, int mode, std::uintptr_t item) {
            coop::game::PouchEntry entry;
            if (mode < 2 || mode > 4 || !HasPartner() || !coop::game::ReadPouchItem(item, entry) || coop::transfers::WhyNotGive(entry) != nullptr)
                return;
            const auto type = Read<std::uintptr_t>(window + 0x3628);
            for (int n = 0; n < 4; n++)
                if (!Plausible(Button(window, n)) || !Plausible(Read<std::uintptr_t>(window + 0x3670 + 8 * n)))
                    return;
            if (!Plausible(type) || !IsVisible(Button(window, 0)) || !IsVisible(Button(window, 1)) || IsVisible(Button(window, 3)))
                return;
            const int n = IsVisible(Button(window, 2)) ? 3 : 2;
            struct {
                const char16_t* m_Text;
                std::int32_t m_Length;
            } text;
            char16_t label[24];
            text.m_Length = ButtonLabel(label);
            text.m_Text = label;
            const int set = reinterpret_cast<int (*)(std::uintptr_t, const char*, const void*, int, std::uintptr_t)>(Base() + SetPaneText)(
                Read<std::uintptr_t>(window + 0x3670 + 8 * n), "T_Btn_00", &text, 1, 0);
            Virtual<bool>(Button(window, n), 0x120, false);  /* niet uitgegrijsd */
            SetVisible(Button(window, n), true);
            Virtual<float>(type, 0xc0, 4.0f + static_cast<float>(n));
            s_Window = window;
            s_Button = n;
            s_WindowItem = item;
            static int s_Logs = 0;
            if (s_Logs++ < 20)
                Logging.Log("[botw-coop] geven in het menu : extra regel op knop %d (soort %d, %s, tekst %d)", n, mode, entry.m_Name, set);
        }

        HOOK_DEFINE_TRAMPOLINE(WindowOpenHook) {
            static void Callback(std::uintptr_t self, int mode, int unknown, std::uintptr_t item) {
                const bool known = HasVtable(self, WindowVtable, "het keuzemenu", s_WindowWarned);
                /* Het spel zet knop 03 bij het openen niet zelf uit : onze regel van de vorige keer weghalen. */
                if (known && s_Window == self && s_Button != 0)
                    SetVisible(Button(self, s_Button), false);
                s_Window = 0;
                s_Button = 0;
                Orig(self, mode, unknown, item);
                if (known)
                    AddLine(self, mode, item);
            }
        };

        HOOK_DEFINE_TRAMPOLINE(WindowDecideHook) {
            static void Callback(std::uintptr_t self, std::uintptr_t button) {
                if (s_Window != self || s_Button == 0)
                    return Orig(self, button);
                if (button == Button(self, s_Button)) {
                    coop::game::PouchEntry entry;
                    if (HasPartner() && coop::game::ReadPouchItem(s_WindowItem, entry))
                        Push(entry, entry.m_Type == 2 ? ArrowStep : 1, false);
                    /* Voor het spel is dit "annuleren" : het keuzemenu gaat dicht en er gebeurt verder niets. */
                    return Orig(self, Button(self, 0));
                }
                if (s_Button == 2 && Read<std::uint32_t>(button + 0x44) != CancelButtonId) {
                    SetVisible(Button(self, 2), false);
                    s_Button = 0;
                }
                Orig(self, button);
            }
        };

    }

    void Install() {
        ScreenUpdateHook::InstallAtOffset(ScreenUpdate);
        WindowOpenHook::InstallAtOffset(WindowOpen);
        WindowDecideHook::InstallAtOffset(WindowDecide);
        Logging.Log("[botw-coop] geven in het menu : hooks geplaatst (inventaris main+0x%lx, keuzemenu main+0x%lx en main+0x%lx)",
            ScreenUpdate, WindowOpen, WindowDecide);
    }

}
