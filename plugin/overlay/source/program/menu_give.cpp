#include "menu_give.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "give_count.hpp"
#include "key_icons.hpp"
#include "net_probe.hpp"
#include "players.hpp"
#include "session.hpp"
#include "transfers.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>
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
         *   +0x3648 aangewezen PouchItem, +0x3650 zijn vak (0 = geen), +0x365a scherm gaat dicht, +0x363c aantal pagina's,
         *   +0x365c pagina, +0x368c pagina schuift, +0x3a30 welk van de 3 paginadelen.
         *   0xe3c424(scherm, deel, pagina) : een pagina opnieuw vullen, tussen 0xe8a4a0() en 0xe8a4b0() (zoals 0xe3ce58).
         *   A op een voorwerp = vfunc +0x360 = 0xe3bd1c(scherm, knop) : kiest de soort van het keuzemenu. Voor de pijl die op
         *   de boog ligt (label Arrow en PouchItem +0x24) klinkt daar alleen een foutgeluid en komt er geen menu.
         * Keuzemenu = SystemWindow (vtable 0x1cfffe0) : openen = vfunc +0x4e0 = 0xe572d4(venster, soort, ?, PouchItem) ;
         *   gekozen = 0xe59948(venster, knop), knop-id op +0x44. Knoppen Pa_Btn_00..03 (id 0x5c..0x5f, 00 = annuleren) op
         *   +0x36a8 + 8 n, tekstlayouts op +0x3670 + 8 n (vak T_Btn_00), animatie "Type" op +0x3628 : beeld 4 + aantal - 1.
         *   Soort 2/3 = materiaal/eten, 4 = uitrusten, 5 = afdoen (draagt Link het). Het spel gebruikt hoogstens 3 knoppen en leidt uit "is knop 02 zichtbaar"
         *   (+0x3a bit 4) af wat knop 01 betekent : staat onze regel op 02, dan verbergen we hem weer voor het spel kiest.
         *   Een pijl krijgt soort 4 met alleen Uitrusten. Update = vfunc +0x300 = 0xe59638. Neemt het venster geen knoppen aan
         *   (tijdens een druk), dan staat bit 1 van *(+0x38)+0x38 uit ; na een uitgegrijsde keuze zet 0xe59968 hem weer aan en
         *   blijft het menu open. 0xf52b9c(knop, false) = de knop indrukken, zo doet het spel dat ook met B (0xe59728).
         *   Geluid = vfunc +0x210(venster, naam).
         */
        constexpr std::uintptr_t ScreenVtable = 0x1cf9ad8, ScreenUpdate = 0xe399f4;
        constexpr std::uintptr_t ScreenPress = 0xe3bd1c;
        constexpr std::uintptr_t FillPage = 0xe3c424, FillBegin = 0xe8a4a0, FillEnd = 0xe8a4b0;
        constexpr std::uintptr_t CurrentState = 0x14039bc, StateIdle = 0x1e2f148;
        constexpr std::uintptr_t WindowVtable = 0x1cfffe0, WindowOpen = 0xe572d4, WindowDecide = 0xe59948, WindowUpdate = 0xe59638;
        constexpr std::uintptr_t SetPaneText = 0xf61770, PressButton = 0xf52b9c;
        constexpr std::uint32_t CancelButtonId = 0x5c;
        constexpr int ArrowType = 2;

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
            return coop::session::g_Remote.Id() != 0 || coop::players::Many();
        }

        /* ---- Inventarisscherm ---- */

        /* Het scherm wacht op een knop : geen keuzemenu open. Er mag nog een bladzijde schuiven. */
        bool IsWaiting(std::uintptr_t self) {
            using IndexFn = int (*)(const std::uintptr_t*);
            if (Read<std::uint8_t>(self + 0x365a) != 0)
                return false;
            const auto* current = reinterpret_cast<const std::uintptr_t* (*)(std::uintptr_t)>(Base() + CurrentState)(self + 0x178);
            const auto* idle = reinterpret_cast<const std::uintptr_t*>(Base() + StateIdle);
            if (current == nullptr || *current == 0 || *idle == 0)
                return false;
            return reinterpret_cast<IndexFn>(Read<std::uintptr_t>(*current + 0x10))(current)
                   == reinterpret_cast<IndexFn>(Read<std::uintptr_t>(*idle + 0x10))(idle);
        }

        /* En er schuift niets : dan sorteert het spel zelf ook. */
        bool IsIdle(std::uintptr_t self) {
            return Read<std::int32_t>(self + 0x368c) == 0 && IsWaiting(self);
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

        void Push(const coop::game::PouchEntry& item, int count, int to) {
            if (!coop::transfers::PushMenuPick({ item, count, to }))
                Logging.Log("[botw-coop] geven in het menu : wachtrij vol, %s niet aangeboden", item.m_Name);
        }

        bool s_ScreenWarned = false;

        HOOK_DEFINE_TRAMPOLINE(ScreenUpdateHook) {
            static void Callback(std::uintptr_t self) {
                Orig(self);
                if (!HasVtable(self, ScreenVtable, "het inventarisscherm", s_ScreenWarned))
                    return;
                coop::transfers::g_InventoryMs.store(coop::clock::NowMs(), std::memory_order_relaxed);
                if (!IsWaiting(self))
                    return;
                const std::uint64_t now = coop::clock::NowMs();
                [[maybe_unused]] const bool opened = now - g_BagMs.exchange(now, std::memory_order_relaxed) > 500;
#ifdef COOP_TEST_KIT
                static int s_Page = -1;
                if (const int page = Read<std::int32_t>(self + 0x365c); opened || page != s_Page) {
                    s_Page = page;
                    Logging.Log("[botw-coop] tas (test) : bladzijde %d van %d", page, Read<std::int32_t>(self + 0x363c));
                }
#endif
                if (!IsIdle(self))
                    return;
                if (coop::transfers::g_InventoryChanged.exchange(false, std::memory_order_acquire))
                    RefreshPages(self);
            }
        };

        /* ---- Extra regel in het keuzemenu ---- */

        std::uintptr_t s_Window = 0;   /* venster met onze regel ; 0 = geen */
        int s_Button = 0;              /* 2 of 3 : Pa_Btn_02 of Pa_Btn_03 ; 1 : in plaats van Uitrusten (pijl op de boog) */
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
            if (coop::players::Many())
                return ToUtf16(Tr("Geven aan...", "Give to..."), out, 24);
            const auto name = coop::net_probe::Name(coop::session::g_Remote.Id());
            char16_t name16[24];
            const int length = ToUtf16(name.c, name16, 13);
            char text[64], shown[sizeof(name.c)];
            std::snprintf(shown, sizeof(shown), "%s", name.c);
            if (length <= 8) {
                std::snprintf(text, sizeof(text), Tr("Aan %s geven", "Give to %s"), shown);
                return ToUtf16(text, out, 24);
            }
            const int n = ToUtf16(Tr("Aan ", "To "), out, 24);
            std::memcpy(out + n, name16, (length + 1) * sizeof(char16_t));
            return n + length;
        }

        void SetLine(std::uintptr_t window, int n, const char16_t* label, int length) {
            const struct {
                const char16_t* m_Text;
                std::int32_t m_Length;
            } text { label, length };
            reinterpret_cast<int (*)(std::uintptr_t, const char*, const void*, int, std::uintptr_t)>(Base() + SetPaneText)(
                Read<std::uintptr_t>(window + 0x3670 + 8 * n), "T_Btn_00", &text, 1, 0);
        }

        void SetGiveLine(std::uintptr_t window, int n) {
            char16_t label[24];
            const int length = ButtonLabel(label);
            SetLine(window, n, label, length);
        }

        void AddLine(std::uintptr_t window, int mode, std::uintptr_t item) {
            coop::game::PouchEntry entry;
            if (mode < 2 || mode > 5 || /* 5 : wapen, boog of schild dat Link draagt (Afdoen, Weggooien) */ !HasPartner() || !coop::game::ReadPouchItem(item, entry) || coop::transfers::WhyNotGive(entry) != nullptr)
                return;
            const auto type = Read<std::uintptr_t>(window + 0x3628);
            for (int n = 0; n < 4; n++)
                if (!Plausible(Button(window, n)) || !Plausible(Read<std::uintptr_t>(window + 0x3670 + 8 * n)))
                    return;
            if (!Plausible(type) || !IsVisible(Button(window, 0)) || !IsVisible(Button(window, 1)) || IsVisible(Button(window, 3)))
                return;
            /* De pijl op de boog : Uitrusten heeft geen zin, onze regel komt op die plek. */
            const int n = entry.m_Type == ArrowType && entry.m_Equipped ? 1 : IsVisible(Button(window, 2)) ? 3 : 2;
            SetGiveLine(window, n);
            Virtual<bool>(Button(window, n), 0x120, false);  /* niet uitgegrijsd */
            if (n > 1) {
                SetVisible(Button(window, n), true);
                Virtual<float>(type, 0xc0, 4.0f + static_cast<float>(n));
            }
            s_Window = window;
            s_Button = n;
            s_WindowItem = item;
            static int s_Logs = 0;
            if (s_Logs++ < 20)
                Logging.Log("[botw-coop] geven in het menu : extra regel op knop %d (soort %d, %s)", n, mode, entry.m_Name);
        }

        /* ---- Hoeveel : onze regel wordt "< 5 / 200 >" ----
         * De draad van het menu begint en stopt, de padlezing telt (give_count.hpp). Zolang het duurt krijgt het spel alleen A :
         * dat drukt onze regel nog een keer in, en dan gaat het aanbod weg. */
        std::atomic<int> s_Max { 0 };                 /* 0 : er wordt niet gekozen */
        std::atomic<int> s_Value { 1 };
        std::atomic<std::uint32_t> s_Round { 0 };     /* padlezing : opnieuw beginnen bij s_Value */
        std::atomic<std::uint64_t> s_AliveMs { 0 };   /* het venster loopt nog ; anders krijgt het spel zijn knoppen terug */
        std::atomic<bool> s_Back { false };           /* B */
        std::atomic<bool> s_StickTaken { false };
        int s_ShownValue = 0, s_ShownMax = 0;

        /* Met drie of vier spelers eerst "< P3 Naam >" : s_Value is dan de plaats in s_Who. */
        std::atomic<bool> s_Choosing { false };
        int s_Who[coop::players::Max] = {};
        int s_To = 0;

        /* Iedereen op volgorde van nummer ; geeft het aantal terug. */
        int ListPlayers() {
            int n = 0;
            for (int id = coop::players::g_Table.Next(0); id != 0 && n < coop::players::Max; id = coop::players::g_Table.Next(id)) {
                if (n > 0 && id == s_Who[0])
                    break;
                s_Who[n++] = id;
            }
            return n;
        }

        /* Hoeveel er van het gekozen voorwerp weg kan ; 0 : het gaat niet (meer). */
        int Limit(coop::game::PouchEntry& entry) {
            return HasPartner() && coop::game::ReadPouchItem(s_WindowItem, entry) && coop::transfers::WhyNotGive(entry) == nullptr
                ? coop::transfers::MaxGive(entry) : 0;
        }

        bool Counting(std::uint64_t now) {
            return s_Max.load(std::memory_order_acquire) != 0 && now < s_AliveMs.load(std::memory_order_relaxed) + 500;
        }

        void CountFrom(int value, int max) {
            s_Back.store(false, std::memory_order_relaxed);
            s_AliveMs.store(coop::clock::NowMs(), std::memory_order_relaxed);
            s_Value.store(value, std::memory_order_relaxed);
            s_Round.fetch_add(1, std::memory_order_relaxed);
            s_Max.store(max, std::memory_order_release);
        }

        void ShowCount(std::uintptr_t window) {
            const int max = s_Max.load(std::memory_order_relaxed), read = s_Value.load(std::memory_order_relaxed);
            const int value = read < max ? read : max;
            if (value == s_ShownValue && max == s_ShownMax)
                return;
            if (s_ShownMax != 0)
                Virtual<const char*>(window, 0x210, value > s_ShownValue ? "mc_ShopCountUp" : "mc_ShopCountDown");
            s_ShownValue = value;
            s_ShownMax = max;
            char text[64];
            char16_t label[24];
            if (s_Choosing.load(std::memory_order_relaxed))
                std::snprintf(text, sizeof(text), "< %s >", coop::net_probe::ShortName(s_Who[value - 1], 12).c);
            else
                std::snprintf(text, sizeof(text), "< %d / %d >", value, max);
            SetLine(window, s_Button, label, ToUtf16(text, label, 24));
        }

        /* Neemt het venster nu knoppen aan ? */
        std::uint32_t* InputFlags(std::uintptr_t window) {
            return reinterpret_cast<std::uint32_t*>(Read<std::uintptr_t>(window + 0x38) + 0x38);
        }

        HOOK_DEFINE_TRAMPOLINE(WindowUpdateHook) {
            static void Callback(std::uintptr_t self) {
                Orig(self);
                const int max = s_Max.load(std::memory_order_relaxed);
                if (self != s_Window || max == 0)
                    return;
                s_AliveMs.store(coop::clock::NowMs(), std::memory_order_relaxed);
                const bool back = s_Back.exchange(false, std::memory_order_acquire);
                if ((*InputFlags(self) & 2) == 0)
                    return;   /* A is net ingedrukt */
                coop::game::PouchEntry entry;
                const int limit = Limit(entry);
                const bool choosing = s_Choosing.load(std::memory_order_relaxed);
                /* De gekozen speler, of een uit de rij, viel weg. */
                bool gone = !choosing && !coop::net_probe::Online(s_To);
                for (int i = 0; choosing && i < max; i++)
                    gone |= !coop::net_probe::Online(s_Who[i]);
                if (limit < 1 || gone) {   /* vriend weg, of het voorwerp is op : menu dicht, zoals met B */
                    s_Max.store(0, std::memory_order_relaxed);
                    reinterpret_cast<bool (*)(std::uintptr_t, bool)>(Base() + PressButton)(Button(self, 0), false);
                    return;
                }
                if (back) {
                    s_Max.store(0, std::memory_order_relaxed);
                    s_Choosing.store(false, std::memory_order_relaxed);
                    SetGiveLine(self, s_Button);
                    Virtual<const char*>(self, 0x210, "mc_Cancel");
                    return;
                }
                if (!choosing && limit != max)
                    CountFrom(s_Value.load(std::memory_order_relaxed), limit);
                ShowCount(self);
            }
        };

        /* ---- Openen en kiezen ---- */

        std::uintptr_t s_ArrowOnBow = 0;   /* PouchItem dat voor het spel even niet uitgerust is */

        void RestoreArrow() {
            if (s_ArrowOnBow != 0)
                *reinterpret_cast<std::uint8_t*>(s_ArrowOnBow + 0x24) = 1;
            s_ArrowOnBow = 0;
        }

        HOOK_DEFINE_TRAMPOLINE(ScreenPressHook) {
            static void Callback(std::uintptr_t self, std::uintptr_t button) {
                coop::game::PouchEntry entry;
                const auto item = HasVtable(self, ScreenVtable, "het inventarisscherm", s_ScreenWarned) ? Read<std::uintptr_t>(self + 0x3648) : 0;
                if (Plausible(item) && HasPartner() && coop::game::ReadPouchItem(item, entry) && entry.m_Type == ArrowType && entry.m_Equipped
                    && coop::transfers::WhyNotGive(entry) == nullptr) {
                    /* Zonder dit krijgt de pijl op de boog geen keuzemenu. WindowOpenHook kan nog binnen Orig lopen. */
                    s_ArrowOnBow = item;
                    *reinterpret_cast<std::uint8_t*>(item + 0x24) = 0;
                }
                Orig(self, button);
                RestoreArrow();
            }
        };

        HOOK_DEFINE_TRAMPOLINE(WindowOpenHook) {
            static void Callback(std::uintptr_t self, int mode, int unknown, std::uintptr_t item) {
                RestoreArrow();
                const bool known = HasVtable(self, WindowVtable, "het keuzemenu", s_WindowWarned);
                /* Het spel zet knop 03 bij het openen niet zelf uit : onze regel van de vorige keer weghalen. */
                if (known && s_Window == self && s_Button > 1)
                    SetVisible(Button(self, s_Button), false);
                s_Max.store(0, std::memory_order_relaxed);
                s_Choosing.store(false, std::memory_order_relaxed);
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
                const int max = s_Max.load(std::memory_order_relaxed);
                if (button == Button(self, s_Button)) {
                    coop::game::PouchEntry entry;
                    const int limit = Limit(entry);
                    const bool chosen = max != 0 && s_Choosing.exchange(false, std::memory_order_relaxed);
                    if (chosen)
                        s_To = s_Who[s_Value.load(std::memory_order_relaxed) - 1];
                    else if (max == 0 && limit > 0) {
                        const int players = coop::players::Many() ? ListPlayers() : 0;
                        s_To = coop::session::g_Remote.Id();
                        if (players > 1) {
                            int at = 1;   /* de maat eerst : meestal staat die naast je */
                            for (int i = 0; i < players; i++)
                                if (s_Who[i] == s_To)
                                    at = i + 1;
                            s_ShownMax = 0;
                            s_Choosing.store(true, std::memory_order_relaxed);
                            CountFrom(at, players);
                            ShowCount(self);
                            *InputFlags(self) |= 2;
                            return;
                        }
                    }
                    if ((max == 0 || chosen) && limit > 1) {
                        s_ShownMax = 0;
                        CountFrom(1, limit);
                        ShowCount(self);
                        *InputFlags(self) |= 2;   /* het menu blijft open */
                        return;
                    }
                    const int count = max == 0 || chosen ? 1 : s_Value.load(std::memory_order_relaxed);
                    s_Max.store(0, std::memory_order_relaxed);
                    if (limit > 0)
                        Push(entry, count < limit ? count : limit, s_To);
                    /* Voor het spel is dit "annuleren" : het keuzemenu gaat dicht en er gebeurt verder niets. */
                    return Orig(self, Button(self, 0));
                }
                s_Max.store(0, std::memory_order_relaxed);
                if (s_Button == 2 && Read<std::uint32_t>(button + 0x44) != CancelButtonId) {
                    SetVisible(Button(self, 2), false);
                    s_Button = 0;
                }
                Orig(self, button);
            }
        };

    }

    std::uint64_t FilterPad(std::uint64_t buttons) {
        constexpr std::uint64_t ButtonA = 1ull << 0, ButtonB = 1ull << 1, StickClicks = 3ull << 4;
        static coop::GiveCount s_Count;
        static std::uint32_t s_Seen = 0;
        static std::uint64_t s_Before = 0, s_Taken = 0;
        const auto now = coop::clock::NowMs();
        const bool counting = Counting(now);
        const auto pressed = buttons & ~s_Before;
        s_Before = buttons;
        if (counting) {
            if (const auto round = s_Round.load(std::memory_order_relaxed); round != s_Seen) {
                s_Seen = round;
                s_Count.Start(s_Value.load(std::memory_order_relaxed), s_Max.load(std::memory_order_relaxed));
            }
            if (s_Count.Feed((buttons & ButtonA) != 0 ? 0 : buttons, now))
                s_Value.store(s_Count.Value(), std::memory_order_relaxed);
            if ((pressed & ButtonB) != 0)
                s_Back.store(true, std::memory_order_release);
            s_Taken |= buttons & ~(ButtonA | StickClicks);
        }
        /* Wat bij het stoppen nog vaststaat, krijgt het spel pas bij een volgende druk. */
        s_Taken &= buttons;
        s_StickTaken.store(counting || (s_Taken & coop::StickLMask) != 0, std::memory_order_relaxed);
        return buttons & ~s_Taken;
    }

    bool StickTaken() { return s_StickTaken.load(std::memory_order_relaxed); }

    bool HelpText(char* out, std::size_t cap) {
        if (!Counting(coop::clock::NowMs()))
            return false;
        coop::key_icons::Fill(s_Choosing.load(std::memory_order_relaxed)
            ? Tr("Links/rechts: aan wie \xc2\xb7 {A}: kiezen \xc2\xb7 {B}: terug", "Left/right: to whom \xc2\xb7 {A}: choose \xc2\xb7 {B}: back")
            : Tr("Links/rechts 1 \xc2\xb7 Omhoog/omlaag 10 \xc2\xb7 {A} geven \xc2\xb7 {B} terug",
                                         "Left/right: 1 \xc2\xb7 Up/down: 10 \xc2\xb7 {A}: give \xc2\xb7 {B}: back"), out, cap);
        return true;
    }

    void Install() {
        ScreenUpdateHook::InstallAtOffset(ScreenUpdate);
        ScreenPressHook::InstallAtOffset(ScreenPress);
        WindowOpenHook::InstallAtOffset(WindowOpen);
        WindowUpdateHook::InstallAtOffset(WindowUpdate);
        WindowDecideHook::InstallAtOffset(WindowDecide);
        Logging.Log("[botw-coop] geven in het menu : hooks geplaatst (inventaris main+0x%lx en main+0x%lx, keuzemenu main+0x%lx, main+0x%lx en main+0x%lx)",
            ScreenUpdate, ScreenPress, WindowOpen, WindowUpdate, WindowDecide);
    }

}
