#include "key_tips.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "icon_memory.hpp"
#include "key_board.hpp"
#include "pad_sheet.hpp"
#include "key_icons.hpp"
#include "tip_rules.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>
#include <cstdio>
#include <cstring>

namespace coop::key_tips {

    namespace rules = coop::tip_rules;
    namespace draw = coop::tip_draw;
    using icon_rules::Set;
    using rules::Device;

    namespace {

        /*
         * Adressen in main van BotW 1.9.0, gelezen in dumps/main_1.9.0.bin op 2026-12-27.
         *
         * 0x13ea584(uitleg, soort, teksten, naam) zet een uitleg neer, op het scherm MessageTips_00 en op een bladzijde van het pauzemenu.
         *   uitleg : layout +0x8, en per plaatje van 24 bytes vanaf +0x18 : layout van het onderdeel (bovenste vlak +0x18) en zijn animatie
         *   TexPattern. 0x13eab58 kiest daarmee het plaatje en het vlak N_... dat oplicht. Soorten : 0..28, tabel main+0x1727e30, 16 bytes.
         * Animatie : frame +0x20, vtable main+0x1d0eea0, +0xc0 zet het frame (0xf6c85c). Zij verandert alleen het plaatje en welk vlak
         *   N_... er zichtbaar is ; de plaats (+0x30) en de schaal (+0x48) van die vlakken blijven van ons.
         * 0x13e9314(-, bestand, naam, soort) opent het scherm ; bestand main+0x1db1260, namen main+0x1db1090 (16 bytes per soort).
         */
        constexpr std::uintptr_t ShowTip = 0x13ea584, TipTable = 0x1727e30, AnimVtable = 0x1d0eea0;
        constexpr int Images = 4, MaxTips = 16, MaxFiles = 3, Kinds = 29;
        constexpr std::uint32_t FormatRg8 = 0x0901;

        std::uintptr_t Base() { return exl::util::GetMainModuleInfo().m_Total.m_Start; }
        bool Plausible(std::uintptr_t p) { return p >= 0x10000 && (p & 7) == 0 && p < (1ull << 48); }

        template <typename T>
        T Read(std::uintptr_t address) { return *reinterpret_cast<const T*>(address); }

        /* ---- De uitleg op het scherm ---- */

        struct Tip {
            std::uintptr_t m_Object = 0;                 /* 0 : leeg */
            std::uintptr_t m_Layouts[Images] = {}, m_Anims[Images] = {};
            int m_Frames[Images] = {};                   /* wat het spel koos */
            int m_Count = 0;
            std::uint32_t m_Order = 0;                   /* hoger : later neergezet */
        };

        /* In het pauzemenu staan er een paar tegelijk (een lijst). Alleen het spel zelf komt aan de vlakken (Shown en OnFrame) ; de draad van
           de knopplaatjes zegt alleen waarmee er gespeeld wordt. */
        std::atomic_flag s_Lock = ATOMIC_FLAG_INIT;   /* voor de zes hieronder, altijd kort */
        Tip s_Tips[MaxTips];
        std::uint32_t s_Order = 0;
        Device s_Device = Device::Game;
        Set s_Set;
        std::atomic<bool> s_Changed { false };
        bool s_Touched = false;                       /* zolang we niets weten, blijven we overal af */

        struct Locked {
            Locked() {
                for (int spins = 0; s_Lock.test_and_set(std::memory_order_acquire); spins++)
                    if (spins >= 64)
                        svcSleepThread(50000);   /* de draad die het slot heeft kan minder voorrang hebben */
            }
            ~Locked() { s_Lock.clear(std::memory_order_release); }
        };

        /* Overzicht op Systeem : de teksten die er nu staan (met het slot), hun volgnummer, en voor welke er getekend is. */
        key_board::Labels s_Labels;
        std::atomic<std::uint32_t> s_LabelTurn { 1 };
        /* Wat er bij de tekening hoort die nu in het plaatje staat (met het slot), en hoe vaak het al veranderde. 0 : nog niets. */
        key_board::Sheet s_Sheet;
        std::atomic<std::uint32_t> s_SheetTurn { 0 };

        std::uintptr_t FindPane(std::uintptr_t root, const char* name) {
            const auto find = Read<std::uintptr_t>(Read<std::uintptr_t>(root) + 0x60);
            const auto pane = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t, const char*, bool)>(find)(root, name, true);
            return Plausible(pane) ? pane : 0;
        }

        void Put(std::uintptr_t pane, std::uintptr_t field, float value) {
            if (Read<float>(pane + field) == value)
                return;
            *reinterpret_cast<float*>(pane + field) = value;
            *reinterpret_cast<std::uint8_t*>(pane + 0x58) |= 0x10;
        }

        /* Met het slot. */
        void Apply(const Tip& tip) {
            if (s_Device == Device::Game && !s_Touched)
                return;
            s_Touched = true;
            for (int k = 0; k < tip.m_Count; k++) {
                const auto root = Read<std::uintptr_t>(tip.m_Layouts[k] + 0x18), anim = tip.m_Anims[k];
                if (!Plausible(root))
                    continue;
                const auto look = rules::LookOf(s_Device, s_Set, tip.m_Frames[k]);
                const auto light = FindPane(root, rules::Groups[look.m_Frame]);
                if (light == 0)
                    continue;   /* ziet er anders uit dan we kennen */
                if (Read<float>(anim + 0x20) != static_cast<float>(look.m_Frame))
                    reinterpret_cast<void (*)(std::uintptr_t, float)>(Read<std::uintptr_t>(Read<std::uintptr_t>(anim) + 0xc0))(anim, static_cast<float>(look.m_Frame));
                Put(light, 0x34, 0.0f);
                Put(light, 0x48, look.m_Light ? 1.0f : 0.0f);
                Put(light, 0x4c, look.m_Light ? 1.0f : 0.0f);
                for (const auto& part : tip_panes::Panes)
                    if (const auto pane = part.m_Frame == look.m_Frame ? FindPane(root, part.m_Name) : 0; pane != 0) {
                        const auto at = rules::PaneAt(part, s_Device, s_Set);
                        Put(pane, 0x30, at.m_X);
                        Put(pane, 0x34, at.m_Y);
                        Put(pane, 0x48, at.m_ScaleX);
                        Put(pane, 0x4c, at.m_ScaleY);
                    }
            }
        }

        /* Speldraad, vlak nadat het spel de uitleg heeft neergezet. */
        void Shown(std::uintptr_t object, std::uint32_t kind) {
            Tip tip;
            tip.m_Object = object;
            tip.m_Count = rules::ImagesOf(Read<std::uint32_t>(Base() + TipTable + 16 * (kind < Kinds ? kind : 0)));
            for (int k = 0; k < tip.m_Count; k++) {
                tip.m_Layouts[k] = Read<std::uintptr_t>(object + 0x18 + 0x18 * k);
                tip.m_Anims[k] = Read<std::uintptr_t>(object + 0x20 + 0x18 * k);
                if (!Plausible(tip.m_Layouts[k]) || !Plausible(tip.m_Anims[k]) || Read<std::uintptr_t>(tip.m_Anims[k]) != Base() + AnimVtable)
                    return;
                tip.m_Frames[k] = static_cast<int>(Read<float>(tip.m_Anims[k] + 0x20) + 0.5f);
                if (tip.m_Frames[k] < 0 || tip.m_Frames[k] >= draw::Frames)
                    return;
            }
            const Locked locked;
            Tip* place = &s_Tips[0];
            for (auto& t : s_Tips) {
                if (t.m_Object == object) {
                    place = &t;
                    break;
                }
                if (t.m_Order < place->m_Order)
                    place = &t;
            }
            tip.m_Order = ++s_Order;
            *place = tip;
            Apply(tip);
#ifndef COOP_REMOTE_PAD
            static bool s_Told = false;
            if (s_Told)
                return;
            s_Told = true;
#endif
            Logging.Log("[botw-coop] knopplaatjes : uitleg %u, %d plaatjes (frames %d %d %d), apparaat %d", kind, tip.m_Count, tip.m_Frames[0], tip.m_Frames[1],
                tip.m_Frames[2], static_cast<int>(s_Device));
        }

        HOOK_DEFINE_TRAMPOLINE(ShowTipHook) {
            static void Callback(std::uintptr_t object, std::uint32_t kind, const void* texts, const void* label) {
                Orig(object, kind, texts, label);
                Shown(object, kind);
            }
        };

        /* Bestaat die uitleg nog ? Het pauzemenu kan intussen zijn opgeruimd. */
        bool Alive(const Tip& tip) {
            using coop::game::CanReadMemory;
            if (!CanReadMemory(tip.m_Object, 0x90))
                return false;
            for (int k = 0; k < tip.m_Count; k++) {
                std::uintptr_t layout = 0, anim = 0, vtable = 0;
                if (!icon_memory::Get(tip.m_Object + 0x18 + 0x18 * k, layout) || !icon_memory::Get(tip.m_Object + 0x20 + 0x18 * k, anim)
                        || layout != tip.m_Layouts[k] || anim != tip.m_Anims[k] || !CanReadMemory(anim, 0x68) || !icon_memory::Get(anim, vtable)
                        || vtable != Base() + AnimVtable)
                    return false;
                const auto root = icon_memory::Follow(layout + 0x18), rootVtable = icon_memory::Follow(root);
                if (rootVtable < Base() || rootVtable - Base() > 0x2000000)
                    return false;
            }
            return true;
        }

        /* ---- Tekeningen ---- */

        /* Alle tekeningen van een soort achter elkaar, klein bewaard (tip_rules::PackRow). */
        struct Bank {
            const char* m_Name;
            std::uint8_t* m_Data;
            std::uint32_t m_Room;
            int m_Count;
            std::uint32_t m_Used = 0;
            std::uint32_t m_At[draw::Sheets] = {};
            bool m_Done[draw::Sheets] = {};
            int m_Ready = 0;
            std::uint32_t m_Turn = 1;     /* nieuwe tekeningen : alles opnieuw neerzetten */
            std::uint64_t m_Us = 0;
            bool m_Failed = false;        /* past niet : dan blijft alles zoals het spel het tekent */
            int m_First = 0;              /* het eerste plaatje van deze soort */
        };
        std::uint8_t s_OldData[0x30000], s_PadData[0x18000], s_KeyData[0x18000], s_BoardData[0x20000];
        Bank s_Old { "van het spel", s_OldData, sizeof(s_OldData), draw::Sheets }, s_Pad { "controller", s_PadData, sizeof(s_PadData), draw::Sheets },
            s_Keys { "toetsenbord", s_KeyData, sizeof(s_KeyData), draw::Views }, s_Board { "overzicht", s_BoardData, sizeof(s_BoardData), draw::Sheets - draw::Views };
        Device s_PadDevice = Device::Game;
        Set s_KeySet;
        key_board::Plan s_Plan;           /* hoort bij s_KeySet en s_BoardLabels */
        key_board::Labels s_BoardLabels;
        std::uint32_t s_BoardTurn = 0;

        constexpr int MaxRow = 2 * 576;
        /* Hier wordt nu aan gewerkt. */
        struct {
            Bank* m_Bank = nullptr;
            int m_Item = 0, m_Row = 0;
            std::uint32_t m_At = 0;
        } s_Job;
        draw::Scene s_Scene;
        std::uint8_t s_Rows[2][MaxRow], s_PutRow[MaxRow];

        void Reset(Bank& bank) {
            if (s_Job.m_Bank == &bank)
                s_Job.m_Bank = nullptr;
            bank.m_Used = 0;
            bank.m_Ready = 0;
            bank.m_Us = 0;
            bank.m_Failed = false;
            bank.m_Turn++;
            std::memset(bank.m_Done, 0, sizeof(bank.m_Done));
        }

        std::uintptr_t s_Files[MaxFiles] = {};
        int s_FileCount = 0;

        std::uintptr_t Pixels(std::uintptr_t file, int sheet) {
            static std::uint32_t s_Hints[draw::Sheets] = {};
            const auto size = draw::Sizes[sheet];
            return icon_memory::FindPixels(file, rules::Names[sheet], s_Hints[sheet], FormatRg8, static_cast<std::uint32_t>(size.m_W),
                static_cast<std::uint32_t>(size.m_H), 4, rules::Bytes(size));
        }

        /* Een tekening verder rekenen, tot `until`. false : de tijd is om. */
        bool Work(Bank& bank, int item, std::uint64_t until) {
            const auto start = coop::clock::NowUs();
            if (s_Job.m_Bank == nullptr) {
                s_Job = { &bank, item, 0, bank.m_Used };
                if (&bank == &s_Pad)
                    draw::DrawPad(s_Scene, s_PadDevice == Device::PlayStation ? draw::Style::PlayStation : draw::Style::Xbox, item);
                else if (&bank == &s_Keys)
                    rules::DrawKeys(s_Scene, s_KeySet, item);
                else if (&bank == &s_Board && item == draw::Views)
                    s_Plan.Start(s_KeySet, s_BoardLabels);
                else if (&bank == &s_Board)
                    s_Scene.Clear();   /* het zijaanzicht van de controller : leeg */
            }
            Bank& b = *s_Job.m_Bank;
            const auto size = draw::Sizes[s_Job.m_Item];
            const auto from = &b == &s_Old ? Pixels(s_Files[0], s_Job.m_Item) : 0;
            const auto stop = [&](bool failed) {
                b.m_Us += coop::clock::NowUs() - start;
                if (failed) {
                    b.m_Failed = true;
                    s_Job.m_Bank = nullptr;
                    Logging.Log("[botw-coop] knopplaatjes : uitleg %s %d lukt niet, die blijft zoals hij is", b.m_Name, s_Job.m_Item);
                }
                return failed;
            };
            if (&b == &s_Old && from == 0)
                return stop(true);
            if (&b == &s_Board && s_Job.m_Item == draw::Views && s_Job.m_Row == 0) {
                while (!s_Plan.Done()) {
                    if (coop::clock::NowUs() >= until)
                        return stop(false);
                    s_Plan.Step(s_KeySet);
                }
                key_board::DrawBoard(s_Scene, s_Plan, s_KeySet);
            }
            for (; s_Job.m_Row < size.m_H; s_Job.m_Row++) {
                if (coop::clock::NowUs() >= until)
                    return stop(false);
                auto* row = s_Rows[s_Job.m_Row & 1];
                const auto* above = s_Job.m_Row > 0 ? s_Rows[(s_Job.m_Row & 1) ^ 1] : nullptr;
                if (&b == &s_Old) {
                    for (int x = 0; x < size.m_W; x++)
                        std::memcpy(row + 2 * x, reinterpret_cast<const void*>(from + rules::Address(x, s_Job.m_Row, size.m_W)), 2);
                } else {
                    std::memset(row, 0, static_cast<std::size_t>(2 * size.m_W));
                    icon_draw::Row(s_Scene, s_Job.m_Row, size.m_W, row);
                    if (&b == &s_Board)
                        for (int x = 0; x < size.m_W; x++)
                            row[2 * x] = key_board::Linear(row[2 * x]);
                }
                const int used = rules::PackRow(row, above, size.m_W, b.m_Data + b.m_Used, static_cast<int>(b.m_Room - b.m_Used));
                if (used < 0)
                    return stop(true);
                b.m_Used += static_cast<std::uint32_t>(used);
            }
            b.m_At[s_Job.m_Item] = s_Job.m_At;
            b.m_Done[s_Job.m_Item] = true;
            b.m_Ready++;
            s_Job.m_Bank = nullptr;
            stop(false);
            if (b.m_Ready == b.m_Count)
                Logging.Log("[botw-coop] knopplaatjes : uitleg %s klaargezet, %d plaatjes in %u bytes, %lu us rekenen", b.m_Name, b.m_Count, b.m_Used,
                    static_cast<unsigned long>(b.m_Us));
            return true;
        }

        /* Alles van een soort. true : klaar, of het lukt niet. */
        bool WorkAll(Bank& bank, std::uint64_t until) {
            while (!bank.m_Failed && bank.m_Ready < bank.m_Count) {
                int item = bank.m_First;
                while (bank.m_Done[item])
                    item++;
                if (!Work(bank, item, until) && !bank.m_Failed)
                    return false;
            }
            return true;
        }

        /* ---- Neerzetten ---- */

        struct Placed {
            const Bank* m_Bank = nullptr;
            std::uint32_t m_Turn = 0, m_Sample = 0;
        };
        /* Alles voor een toetsenbord. */
        bool WorkKeys(std::uint64_t until) { return WorkAll(s_Keys, until) && WorkAll(s_Board, until); }
        Placed s_Placed[MaxFiles][draw::Sheets];

        std::uint32_t Sample(std::uintptr_t pixels, int sheet) {
            const auto size = draw::Sizes[sheet];
            std::uint32_t sum = 2166136261u;
            for (int i = 0; i < 97; i++) {
                const auto at = rules::Address((i * 61 + 20) % size.m_W, (i * 37 + 11) % size.m_H, size.m_W);
                sum = (sum ^ Read<std::uint16_t>(pixels + at)) * 16777619u;
            }
            return sum;
        }

        void Place(int file, int sheet, const Bank& bank) {
            auto& placed = s_Placed[file][sheet];
            if (placed.m_Bank == &bank && placed.m_Turn == bank.m_Turn)
                return;
            const auto pixels = Pixels(s_Files[file], sheet);
            if (pixels == 0)
                return;
            const auto start = coop::clock::NowUs();
            const auto size = draw::Sizes[sheet];
            const auto* in = bank.m_Data + bank.m_At[sheet];
            int changed = 0;
            for (int y = 0; y < size.m_H; y++) {
                in = rules::UnpackRow(in, size.m_W, s_PutRow);
                for (int x = 0; x < size.m_W; x += 8) {
                    auto* to = reinterpret_cast<void*>(pixels + rules::Address(x, y, size.m_W));
                    const std::size_t bytes = static_cast<std::size_t>(2 * (size.m_W - x < 8 ? size.m_W - x : 8));
                    if (std::memcmp(to, s_PutRow + 2 * x, bytes) != 0) {   /* elke bladzijde waar we in schrijven, laadt Ryujinx opnieuw */
                        std::memcpy(to, s_PutRow + 2 * x, bytes);
                        changed++;
                    }
                }
            }
            placed = { &bank, bank.m_Turn, Sample(pixels, sheet) };
            Logging.Log("[botw-coop] knopplaatjes : plaatje %d van de uitleg is nu %s (%d stukjes, %lu us)", sheet, bank.m_Name, changed,
                static_cast<unsigned long>(coop::clock::NowUs() - start));
        }

    }

    void Install() {
        ShowTipHook::InstallAtOffset(ShowTip);
        Logging.Log("[botw-coop] knopplaatjes : haak op de uitleg geplaatst (main+0x%lx)", ShowTip);
    }

    /* ---- Het overzicht op Systeem ---- */

    namespace {

        /*
         * Deel van de bladzijde (0xdceb74) : layout Pa_AllTips_00 op +0x168, bovenste vlak op layout +0x18 (PaAllControllerTipsNN_00). Daarin
         * N_Kihon_00 (te voet), N_Uma_00 (paard en motor) en N_Suna_00 (zeehond) ; het spel zet er een aan. Wat de speler al heeft, zet het aan
         * met de animaties op +0x178 (OpenL, OpenZR, OpenR, OpenY, OpenPlusMinus, OpenCrossKey, OpenRStickPress) : vak +0xd8 is het laatste
         * beeld, dan is alles te zien. 0xdcf0bc zet die beelden en de teksten van het kruis en van plus en min opnieuw, maar niet elk beeld.
         * De blauwe lijnen zijn losse vlakken P_Line_* en Nt_TipsLineCircle_* ; een P_Line die niet 10 bij 10 is, is een recht stuk van 2 dik in
         * het midden, en die leggen we waar we willen.
         * Vlak : kinderen kop +0x20, eerste +0x28, schakel in een kind +0x8 (volgende +0x10) ; plaats +0x30, draaien +0x44, schaal +0x48,
         * maat +0x50, zichtbaar +0x58 bit 0, ijkpunt +0x5b (bit 0-1 : 0 midden, 1 links, 2 rechts), naam +0xb8. Plaatje : vtable main+0x1d0e408.
         * Tekstvak (main+0x1d0e878) : tekst +0xe0, ruimte +0x118, lengte +0x11a, +0x11c bit 2 letters opnieuw. Tekst zetten main+0xf67384, die kapt af op
         * de ruimte ; ruimte erbij met vak +0xe8 van de vtable (tekstvak, apparaat, lengte), zoals het spel zelf in 0xdceb74 (minigame_menu.cpp).
         */
        constexpr std::uintptr_t TipsLayout = 0x168, PictureVtable = 0x1d0e408, TextVtable = 0x1d0e878, OpenAnims = 0x178, SetText = 0xf67384, Graphics = 0x1e34748;
        constexpr int MaxPieces = 400, MaxBoxes = 60, MaxDepth = 8, Opens = 7;

        struct Piece {
            std::uintptr_t m_Pane = 0;
            std::uintptr_t m_Above[MaxDepth] = {};   /* tot en met de stand (N_Kihon_00) */
            std::uint8_t m_Depth = 0, m_Stand = 0;
            bool m_Straight = false;                 /* een recht stuk lijn */
            std::int8_t m_With = -1;                 /* teken : hoort bij dit tekstvak, of bij een vak op dezelfde plek */
            float m_Was[5] = {};                     /* Fields */
        };
        constexpr std::uintptr_t Fields[5] = { 0x30, 0x34, 0x44, 0x48, 0x4c };
        struct Box {
            Piece m_Place;
            int m_Item = 0;
            float m_WideWas = 0.0f, m_GameWide = 0.0f;   /* breedte van het vlak, en van de tekst van het spel */
            key_board::Words m_Game, m_Put;              /* de tekst van het spel ; wat wij erin zetten */
            bool m_Ours = false;
        };
        /* Alleen de speldraad. */
        struct {
            bool m_Looked = false, m_Good = false, m_Ours = false, m_Told = false;
            Device m_Mode = Device::Game;            /* waarvoor alles nu staat, als m_Ours */
            std::uintptr_t m_Pictures[2] = {};
            float m_Was[2][4] = {};                  /* plaats en schaal zoals het spel ze neerzet */
            std::uintptr_t m_Stands[key_board::Stands] = {};
            Piece m_Pieces[MaxPieces];
            int m_PieceCount = 0;
            Box m_Boxes[MaxBoxes];
            int m_BoxCount = 0;
            std::uintptr_t m_Opens[Opens] = {};
            float m_OpenWas[Opens] = {}, m_OpenLast[Opens] = {};
            pad_sheet::Entries m_Entries;
            pad_sheet::Page m_PadPage;
            std::uint32_t m_SheetTurn = 0;
            key_board::Sheet m_Sheet;
        } s_System;

        bool Starts(const char* name, const char* with) { return std::strncmp(name, with, std::strlen(with)) == 0; }
        const char* NameOf(std::uintptr_t pane) { return reinterpret_cast<const char*>(pane + 0xb8); }
        bool Visible(std::uintptr_t pane) { return (Read<std::uint8_t>(pane + 0x58) & 1) != 0; }

        /* Alle vlakken onder pane ; above : de weg ernaartoe. false : ziet er anders uit dan we kennen. */
        bool Walk(std::uintptr_t pane, std::uintptr_t (&above)[MaxDepth], int depth, int stand) {
            if (depth >= MaxDepth || Read<float>(pane + 0x44) != 0.0f || Read<float>(pane + 0x48) == 0.0f || Read<float>(pane + 0x4c) == 0.0f)
                return false;
            above[depth] = pane;
            const auto head = pane + 0x20;
            int guard = 0;
            for (auto link = Read<std::uintptr_t>(pane + 0x28); link != head; link = Read<std::uintptr_t>(link + 0x8)) {
                if (!Plausible(link) || ++guard > 200)
                    return false;
                const auto child = link - 0x8, vtable = Read<std::uintptr_t>(child);
                const char* name = NameOf(child);
                const bool line = Starts(name, "P_Line_");
                int item = -1;
                const auto items = key_board::ItemsOf(static_cast<key_board::Stand>(stand));
                for (int i = 0; vtable == Base() + TextVtable && i < items.m_Count; i++)
                    if (icon_draw::Same(name, items.m_All[i].m_Pane))
                        item = i;
                /* Een tekstvak dat we niet kennen hoort er niet tussen te staan : een stukje, en die zijn weg als ze niets doen. */
                const bool spare = vtable == Base() + TextVtable && !Starts(name, "T_ControlTitle_");
                if (item >= 0 || line || spare || Starts(name, "Nt_TipsLineCircle_") || Starts(name, "W_Base_") || Starts(name, "T_Icon")) {
                    if (item >= 0 ? s_System.m_BoxCount == MaxBoxes : s_System.m_PieceCount == MaxPieces)
                        return false;
                    Box* box = item >= 0 ? &s_System.m_Boxes[s_System.m_BoxCount++] : nullptr;
                    Piece& piece = box != nullptr ? box->m_Place : s_System.m_Pieces[s_System.m_PieceCount++];
                    piece.m_Pane = child;
                    piece.m_With = -1;   /* alles is met nullen gewist */
                    std::memcpy(piece.m_Above, above, sizeof(piece.m_Above));
                    piece.m_Depth = static_cast<std::uint8_t>(depth + 1);
                    piece.m_Stand = static_cast<std::uint8_t>(stand);
                    piece.m_Straight = line && vtable == Base() + PictureVtable && icon_draw::Abs(Read<float>(child + 0x50) - 10.0f) > 0.1f
                        && icon_draw::Abs(Read<float>(child + 0x54) - 10.0f) < 0.1f;
                    for (int k = 0; k < 5; k++)
                        piece.m_Was[k] = Read<float>(child + Fields[k]);
                    if (box != nullptr) {
                        box->m_Item = item;
                        box->m_WideWas = Read<float>(child + 0x50);
                    }
                } else if (Read<std::uintptr_t>(child + 0x28) != child + 0x20 && !Walk(child, above, depth + 1, stand)) {
                    return false;
                }
            }
            return true;
        }

        /* Waar de ouder van dit vlak staat. false : niet in beeld ; seen uit : dat maakt niet uit. */
        bool PlaceOf(const Piece& piece, key_board::Parent& at, bool seen = true) {
            at = {};
            for (int k = 0; k < piece.m_Depth; k++) {
                if (seen && !Visible(piece.m_Above[k]))
                    return false;
                at.m_X += at.m_ScaleX * Read<float>(piece.m_Above[k] + 0x30);
                at.m_Y += at.m_ScaleY * Read<float>(piece.m_Above[k] + 0x34);
                at.m_ScaleX *= Read<float>(piece.m_Above[k] + 0x48);
                at.m_ScaleY *= Read<float>(piece.m_Above[k] + 0x4c);
            }
            return at.m_ScaleX != 0.0f && at.m_ScaleY != 0.0f;
        }

        std::uintptr_t RootOf(std::uintptr_t page) {
            const auto layout = Read<std::uintptr_t>(page + TipsLayout);
            const auto root = Plausible(layout) ? Read<std::uintptr_t>(layout + 0x18) : 0;
            return Plausible(root) && Plausible(Read<std::uintptr_t>(root)) ? root : 0;
        }

        /* Speldraad : de bladzijde bestaat, dus alles wat eraan hangt ook. */
        bool Look(std::uintptr_t page) {
            const auto root = RootOf(page);
            if (root == 0)
                return false;
            constexpr const char* pictures[] = { "P_NNillust_00", "P_NNillust_01" };
            for (int i = 0; i < 2; i++) {
                const auto pane = FindPane(root, pictures[i]);
                if (pane == 0 || Read<std::uintptr_t>(pane) != Base() + PictureVtable)
                    return false;
                s_System.m_Pictures[i] = pane;
                int k = 0;
                for (const auto field : { 0x30, 0x34, 0x48, 0x4c })
                    s_System.m_Was[i][k++] = Read<float>(pane + static_cast<std::uintptr_t>(field));
            }
            for (int i = 0; i < key_board::Stands; i++) {
                std::uintptr_t above[MaxDepth] = {};
                s_System.m_Stands[i] = FindPane(root, key_board::StandNames[i]);
                if (s_System.m_Stands[i] == 0 || !Walk(s_System.m_Stands[i], above, 0, i))
                    return false;
            }
            for (int i = 0; i < Opens; i++) {
                const auto anim = Read<std::uintptr_t>(page + OpenAnims + 8 * static_cast<std::uintptr_t>(i));
                s_System.m_Opens[i] = Plausible(anim) && Read<std::uintptr_t>(anim) == Base() + AnimVtable ? anim : 0;
                s_System.m_OpenLast[i] = -1.0f;
            }
            /* Welk teken hoort bij welke tekst ? Die staan er vlak naast. */
            for (int i = 0; i < s_System.m_PieceCount; i++) {
                Piece& piece = s_System.m_Pieces[i];
                key_board::Parent at, to;
                if (!Starts(NameOf(piece.m_Pane), "T_Icon") || !PlaceOf(piece, at, false))
                    continue;
                for (int k = 0; k < s_System.m_BoxCount && piece.m_With < 0; k++) {
                    const Piece& box = s_System.m_Boxes[k].m_Place;
                    if (box.m_Stand == piece.m_Stand && PlaceOf(box, to, false) && icon_draw::Abs(at.m_X + piece.m_Was[0] - to.m_X - box.m_Was[0]) < 40.0f
                            && icon_draw::Abs(at.m_Y + piece.m_Was[1] - to.m_Y - box.m_Was[1]) < 3.0f)
                        piece.m_With = static_cast<std::int8_t>(k);
                }
            }
            return s_System.m_PieceCount > 0 && s_System.m_BoxCount > 0;
        }

        void PutText(std::uintptr_t box, const char16_t* text, int length) {
            const struct {
                const char16_t* m_Text;
                std::int32_t m_Length;
            } string { text, length };
            reinterpret_cast<void (*)(std::uintptr_t, const void*, std::uintptr_t)>(Base() + SetText)(box, &string, 0);
        }

        /* Ruimte voor onze teksten, een keer bij het opzetten van de bladzijde (er is dan nog niets getekend). De tekst zelf blijft. */
        void GrowBoxes(std::uintptr_t root) {
            const auto graphics = Read<std::uintptr_t>(Base() + Graphics);
            const auto device = Plausible(graphics) ? Read<std::uintptr_t>(graphics + 0x30) : 0;
            int done = 0, all = 0;
            for (int s = 0; s < key_board::Stands && Plausible(device); s++) {
                const auto items = key_board::ItemsOf(static_cast<key_board::Stand>(s));
                for (int i = 0; i < items.m_Count; i++) {
                    const auto box = FindPane(root, items.m_All[i].m_Pane);
                    const auto text = box != 0 && Read<std::uintptr_t>(box) == Base() + TextVtable ? Read<std::uintptr_t>(box + 0xe0) : 0;
                    if (text < 0x10000 || (text & 1) != 0)
                        continue;
                    all++;
                    char16_t old[key_board::Words::Room] = {};
                    const int length = Read<std::uint16_t>(box + 0x11a), own = items.m_All[i].m_Group ? key_board::GroupRoom : key_board::MaySay(items.m_All[i]) ? key_board::OwnRoom : 0;
                    const int room = own != 0 ? own : length + 14;   /* 14 : « backspace: » ervoor */
                    if (length >= key_board::Words::Room)
                        continue;
                    if (Read<std::uint16_t>(box + 0x118) < room) {
                        std::memcpy(old, reinterpret_cast<const void*>(text), static_cast<std::size_t>(length) * sizeof(char16_t));
                        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t, std::uint32_t)>(Read<std::uintptr_t>(Read<std::uintptr_t>(box) + 0xe8))(box, device,
                            static_cast<std::uint32_t>(room));
                        PutText(box, old, length);
                    }
                    done += Read<std::uint16_t>(box + 0x118) >= room;
                }
            }
            Logging.Log("[botw-coop] knopplaatjes : %d van %d tekstvakken in het overzicht met genoeg ruimte", done, all);
        }

        /* Laat alles zien, ook wat de speler nog niet heeft : anders is er geen vak voor de uitleg. off : weer zoals het spel het had. */
        void Open(bool off) {
            for (int i = 0; i < Opens; i++) {
                const auto anim = s_System.m_Opens[i];
                if (anim == 0)
                    continue;
                const auto call = [anim](std::uintptr_t slot) { return Read<std::uintptr_t>(Read<std::uintptr_t>(anim) + slot); };
                const float now = Read<float>(anim + 0x20);
                if (off) {
                    if (s_System.m_OpenLast[i] >= 0.0f && now == s_System.m_OpenLast[i])
                        reinterpret_cast<void (*)(std::uintptr_t, float)>(call(0xc0))(anim, s_System.m_OpenWas[i]);
                    s_System.m_OpenLast[i] = -1.0f;
                } else if (now != s_System.m_OpenLast[i]) {
                    s_System.m_OpenWas[i] = now;
                    reinterpret_cast<void (*)(std::uintptr_t)>(call(0xd8))(anim);
                    s_System.m_OpenLast[i] = Read<float>(anim + 0x20);
                }
            }
        }

        key_board::Words TextIn(std::uintptr_t box) {
            key_board::Words words;
            const auto text = Read<std::uintptr_t>(box + 0xe0);
            const int length = text >= 0x10000 && (text & 1) == 0 ? Read<std::uint16_t>(box + 0x11a) : 0;
            for (int i = 0; i < length; i++)
                words.Add(Read<char16_t>(text + 2 * static_cast<std::uintptr_t>(i)));
            return words;
        }

        /* Wat staat er nu, en hoe breed ? Verandert het spel een tekst, dan is dat de nieuwe. */
        /* Nooit vertaald ? « Bewegen » staat er in elke taal goed in. */
        bool Leftover(const key_board::Words& words) {
            for (int i = 0; i < s_System.m_BoxCount; i++)
                if (const Box& box = s_System.m_Boxes[i]; box.m_Place.m_Stand == 0 && box.m_Item == 0)
                    return words.Asian() && !TextIn(box.m_Place.m_Pane).Asian();
            return false;
        }

        key_board::Labels LabelsNow() {
            using namespace key_board;
            Labels labels;
            int stand = 0;
            while (stand < Stands && !Visible(s_System.m_Stands[stand]))
                stand++;
            if (stand == Stands)
                return labels;
            labels.m_Stand = static_cast<Stand>(stand);
            Parent at;
            for (int i = 0; i < s_System.m_PieceCount; i++)
                if (const Piece& piece = s_System.m_Pieces[i]; piece.m_Straight && piece.m_Stand == stand && PlaceOf(piece, at))
                    labels.m_Lines += labels.m_Lines < Sheet::MaxLines;
            labels.m_Tongue = Tongue::Other;
            for (int i = 0; i < s_System.m_BoxCount; i++) {
                Box& box = s_System.m_Boxes[i];
                const Item& item = ItemsOf(static_cast<Stand>(box.m_Place.m_Stand)).m_All[box.m_Item];
                if (const Words now = TextIn(box.m_Place.m_Pane); !box.m_Ours || !(now == box.m_Put)) {
                    if (!(now == box.m_Game) || box.m_GameWide == 0.0f) {
                        box.m_Game = now;
                        box.m_GameWide = now.Wide(item.m_Small);
                    }
                    box.m_Ours = false;
                }
                if (box.m_Place.m_Stand == 0 && box.m_Item == 0) {   /* Bewegen */
                    Words move[2];
                    move[0].Add("Bewegen"), move[1].Add("Move");
                    labels.m_Tongue = box.m_Game == move[0] ? Tongue::Dutch : box.m_Game == move[1] ? Tongue::English : Tongue::Other;
                    /* Onze eigen woorden staan in de taal van de mod, ook als het spel zelf in een andere taal staat (gebruiker, 28-12-2026). */
                    if (!coop::config::g_English)
                        labels.m_Tongue = Tongue::Dutch;
                    else if (labels.m_Tongue == Tongue::Dutch)
                        labels.m_Tongue = Tongue::English;
                }
                if (stand == static_cast<int>(Stand::Horse) && box.m_Place.m_Stand == stand && Same(item.m_Pane, BikePane)) {
                    Words jump[2];
                    jump[0].Add(BikeText[0]), jump[1].Add(BikeText[1]);
                    labels.m_Bike = box.m_Game == jump[0] || box.m_Game == jump[1];
                }
            }
            for (int i = 0; i < s_System.m_BoxCount; i++) {   /* nu weten we de taal, en of het de motor is */
                const Box& box = s_System.m_Boxes[i];
                if (box.m_Place.m_Stand != stand || !Visible(box.m_Place.m_Pane) || !PlaceOf(box.m_Place, at))
                    continue;
                const Item& item = ItemsOf(labels.m_Stand).m_All[box.m_Item];
                const bool room = Read<std::uint16_t>(box.m_Place.m_Pane + 0x118) >= (item.m_Group ? GroupRoom : OwnRoom);
                if (room && (item.m_Group || Say(item, labels.m_Tongue, labels.m_Bike) != nullptr))
                    labels.Add(box.m_Item, 0.0f);
                else if (item.m_Own[0] == nullptr && item.m_Names[0] != nullptr && box.m_Game.m_Length > 0 && !Leftover(box.m_Game))
                    labels.Add(box.m_Item, box.m_GameWide);
            }
            return labels;
        }

        /* Twee vakken op dezelfde plek (springen op X of B) : het spel laat er een van zien. */
        bool SameSpot(const Piece& a, const Piece& b) {
            key_board::Parent at, to;
            return PlaceOf(a, at, false) && PlaceOf(b, to, false) && icon_draw::Abs(at.m_X + a.m_Was[0] - to.m_X - b.m_Was[0]) < 1.0f
                && icon_draw::Abs(at.m_Y + a.m_Was[1] - to.m_Y - b.m_Was[1]) < 1.0f;
        }

        void Scale(std::uintptr_t pane, float to) {
            Put(pane, 0x48, to);
            Put(pane, 0x4c, to);
        }

        /* Een tekst van het blad neerzetten ; breedte 0 : niets te zeggen. */
        void PutBox(Box& box, const key_board::Sheet::Put& put) {
            const auto pane = box.m_Place.m_Pane;
            key_board::Parent at;
            if (put.m_Wide == 0.0f || !PlaceOf(box.m_Place, at))
                return Scale(pane, 0.0f);
            key_board::Words words = put.m_Front;
            words.Add(put.m_Own.m_Length > 0 ? put.m_Own : box.m_Game);
            if (!(TextIn(pane) == words)) {
                PutText(pane, words.m_Text, words.m_Length);
                box.m_Put = TextIn(pane);   /* afgekapt als er te weinig ruimte is */
            } else {
                box.m_Put = words;
            }
            box.m_Ours = true;
            const int anchor = Read<std::uint8_t>(pane + 0x5b) & 3;
            const float x = put.m_X + (anchor == 1 ? 0.0f : anchor == 2 ? put.m_Wide : put.m_Wide / 2.0f), wide = icon_draw::Max(box.m_WideWas, put.m_Wide + 8.0f);
            if (Read<float>(pane + 0x50) != wide)
                *reinterpret_cast<std::uint8_t*>(pane + 0x11c) |= 4;
            Put(pane, 0x30, (x - at.m_X) / at.m_ScaleX);
            Put(pane, 0x34, (-put.m_Y - at.m_Y) / at.m_ScaleY);
            Put(pane, 0x48, box.m_Place.m_Was[3]);
            Put(pane, 0x4c, box.m_Place.m_Was[4]);
            Put(pane, 0x50, wide);
        }

        /* Alle lijnstukken op deze bladzijde zoals ze moeten liggen ; wat over is en de rest van de lijnen van het spel : weg. */
        void PutLines(int stand, const key_board::Line* lines, int count) {
            int line = 0;
            for (int i = 0; i < s_System.m_PieceCount; i++) {
                const Piece& piece = s_System.m_Pieces[i];
                key_board::Parent at;
                if (!piece.m_Straight || piece.m_Stand != stand || line >= count || !PlaceOf(piece, at)) {
                    Scale(piece.m_Pane, 0.0f);
                    continue;
                }
                const float wide = Read<float>(piece.m_Pane + 0x50);   /* het spel verandert die bij een paar */
                const auto to = key_board::LayLine(lines[line++], at, Read<std::uint8_t>(piece.m_Pane + 0x5b) & 3, wide > 1.0f ? wide : 1.0f);
                const float values[5] = { to.m_X, to.m_Y, to.m_Turn, to.m_Scale, 1.0f };
                for (int k = 0; k < 5; k++)
                    Put(piece.m_Pane, Fields[k], values[k]);
            }
        }

        /* Xbox en PlayStation : onze tekening is een andere controller, dus de teksten van het spel op een andere hoogte en de lijnen erheen. */
        void PadFrame(Device device) {
            auto& p = s_System;
            int stand = 0;
            while (stand < key_board::Stands && !Visible(p.m_Stands[stand]))
                stand++;
            if (stand == key_board::Stands)
                return;
            pad_sheet::Entries entries;
            int which[pad_sheet::Entries::Room] = {};
            for (int i = 0; i < p.m_BoxCount && entries.m_Count < pad_sheet::Entries::Room; i++) {
                const Box& box = p.m_Boxes[i];
                key_board::Parent at;
                if (box.m_Place.m_Stand != stand || !Visible(box.m_Place.m_Pane) || !PlaceOf(box.m_Place, at))
                    continue;
                if (Leftover(TextIn(box.m_Place.m_Pane))) {
                    Scale(box.m_Place.m_Pane, 0.0f);
                    continue;
                }
                Put(box.m_Place.m_Pane, 0x48, box.m_Place.m_Was[3]);
                Put(box.m_Place.m_Pane, 0x4c, box.m_Place.m_Was[4]);
                const auto& item = key_board::ItemsOf(static_cast<key_board::Stand>(stand)).m_All[box.m_Item];
                bool minus = false;
                for (int k = 0; k < p.m_PieceCount; k++)
                    if (p.m_Pieces[k].m_With == i)
                        minus = TextIn(p.m_Pieces[k].m_Pane).m_Text[0] == 0xe04c;
                which[entries.m_Count] = i;
                entries.Add({ pad_sheet::PartOf(item, minus), at.m_X + at.m_ScaleX * box.m_Place.m_Was[0] > 0.0f, item.m_Small, -at.m_Y - at.m_ScaleY * box.m_Place.m_Was[1] });
            }
            if (!(entries == p.m_Entries) || !p.m_Ours) {
                p.m_Entries = entries;
                p.m_PadPage = pad_sheet::Lay(entries, device == Device::PlayStation ? draw::Style::PlayStation : draw::Style::Xbox);
                Logging.Log("[botw-coop] knopplaatjes : overzicht met een controller, bladzijde %d, %d teksten, %d lijnstukken", stand, entries.m_Count, p.m_PadPage.m_Count);
            }
            Put(p.m_Pictures[0], 0x30, 0.0f);
            Put(p.m_Pictures[0], 0x34, -pad_sheet::PictureY);
            Scale(p.m_Pictures[0], pad_sheet::Scale);
            Scale(p.m_Pictures[1], 0.0f);
            PutLines(stand, p.m_PadPage.m_Lines, p.m_PadPage.m_Count);
            for (int k = 0; k < entries.m_Count; k++) {
                const Piece& place = p.m_Boxes[which[k]].m_Place;
                key_board::Parent at;
                if (PlaceOf(place, at))
                    Put(place.m_Pane, 0x34, (-p.m_PadPage.m_Y[k] - at.m_Y) / at.m_ScaleY);
                for (int i = 0; i < p.m_PieceCount; i++) {   /* zijn teken gaat mee */
                    const Piece& piece = p.m_Pieces[i];
                    if (piece.m_With < 0 || piece.m_Stand != stand)
                        continue;
                    const Piece& with = p.m_Boxes[piece.m_With].m_Place;
                    key_board::Parent to;
                    if ((piece.m_With != which[k] && !SameSpot(with, place)) || !PlaceOf(piece, to))
                        continue;
                    Put(piece.m_Pane, 0x34, (-p.m_PadPage.m_Y[k] - to.m_Y) / to.m_ScaleY);
                    Put(piece.m_Pane, 0x48, piece.m_Was[3]);
                    Put(piece.m_Pane, 0x4c, piece.m_Was[4]);
                }
            }
        }

        /* Precies terug zoals het spel het neerzette. */
        void GiveBack() {
            auto& p = s_System;
            for (int i = 0; i < 2; i++) {
                int k = 0;
                for (const auto field : { 0x30, 0x34, 0x48, 0x4c })
                    Put(p.m_Pictures[i], static_cast<std::uintptr_t>(field), p.m_Was[i][k++]);
            }
            const auto back = [](const Piece& piece) {
                for (int k = 0; k < 5; k++)
                    Put(piece.m_Pane, Fields[k], piece.m_Was[k]);
            };
            for (int i = 0; i < p.m_PieceCount; i++)
                back(p.m_Pieces[i]);
            for (int i = 0; i < p.m_BoxCount; i++) {
                Box& box = p.m_Boxes[i];
                back(box.m_Place);
                if (Read<float>(box.m_Place.m_Pane + 0x50) != box.m_WideWas)
                    *reinterpret_cast<std::uint8_t*>(box.m_Place.m_Pane + 0x11c) |= 4;
                Put(box.m_Place.m_Pane, 0x50, box.m_WideWas);
                if (box.m_Ours && TextIn(box.m_Place.m_Pane) == box.m_Put && !(box.m_Put == box.m_Game))   /* anders zette het spel er net zelf iets in */
                    PutText(box.m_Place.m_Pane, box.m_Game.m_Text, box.m_Game.m_Length);
                box.m_Ours = false;
            }
            Open(true);
            p.m_Ours = false;
        }

    }

    void SystemMade(std::uintptr_t page) {
        std::memset(static_cast<void*>(&s_System), 0, sizeof(s_System));   /* te groot voor de stapel van het spel */
        if (const auto root = RootOf(page); root != 0)
            GrowBoxes(root);
    }

    void SystemFrame(std::uintptr_t page) {
        auto& p = s_System;
        if (!p.m_Looked) {
            p.m_Looked = true;
            p.m_Good = Look(page);
            Logging.Log("[botw-coop] knopplaatjes : overzicht op Systeem %s (%d stukjes, %d teksten)", p.m_Good ? "gevonden" : "ziet er anders uit, blijft zoals het is",
                p.m_PieceCount, p.m_BoxCount);
        }
        if (!p.m_Good)
            return;
        Device device;
        {
            const Locked locked;
            device = s_Device;
        }
        if (p.m_Ours && device != p.m_Mode)
            GiveBack();
        p.m_Mode = device;
        if (device == Device::Xbox || device == Device::PlayStation) {
            PadFrame(device);
            p.m_Ours = true;
            return;
        }
        if (device != Device::Keys)
            return;
        p.m_Ours = true;
        Open(false);
        const auto labels = LabelsNow();
        {
            const Locked locked;
            if (!(labels == s_Labels)) {
                s_Labels = labels;
                s_LabelTurn.fetch_add(1, std::memory_order_release);
            }
            if (const auto turn = s_SheetTurn.load(std::memory_order_relaxed); turn != p.m_SheetTurn) {
                p.m_SheetTurn = turn;
                p.m_Sheet = s_Sheet;
            }
        }
        /* Zolang de tekening nog bij andere teksten hoort, liever even niets. */
        const bool ready = p.m_SheetTurn != 0 && labels.m_Count > 0 && p.m_Sheet.m_Labels == labels;
        Put(p.m_Pictures[0], 0x30, p.m_Sheet.m_CenterX);
        Put(p.m_Pictures[0], 0x34, -key_board::Middle);
        Scale(p.m_Pictures[0], ready ? 1.0f : 0.0f);
        Scale(p.m_Pictures[1], 0.0f);
        PutLines(static_cast<int>(labels.m_Stand), p.m_Sheet.m_Lines, ready ? p.m_Sheet.m_LineCount : 0);
        for (int i = 0; i < p.m_BoxCount; i++) {
            Box& box = p.m_Boxes[i];
            key_board::Sheet::Put put;
            for (int k = 0; ready && k < labels.m_Count; k++)
                if (box.m_Place.m_Stand == static_cast<int>(labels.m_Stand) && labels.m_All[k].m_Item == box.m_Item)
                    put = p.m_Sheet.m_Texts[k];
            PutBox(box, put);
        }
        if (ready && !p.m_Told) {
            p.m_Told = true;
            Logging.Log("[botw-coop] knopplaatjes : overzicht staat er, bladzijde %d, %d teksten, %d van %d lijnstukken", static_cast<int>(labels.m_Stand), labels.m_Count,
                p.m_Sheet.m_LineCount, labels.m_Lines);
        }
    }

    /* ---- De hulpbalk onderaan ---- */

    void FooterFrame(std::uintptr_t layout) {
        /* PauseMenuInfo_00 : Pa_Guide_00..04, elk een PaGuideKeyNormal_00 met het teken in T_Icon_00 (en T_Icon_01, 1,2 keer zo groot, voor
           de schaduw). In die tekstvakken past een teken (4 bytes), dus we ruilen het om. Tekst zetten : PutText. */
        constexpr char16_t Plain[] = { 0xe040, 0xe041 };
        static bool s_Swapped = false, s_Told = false;
        const int pairs = key_icons::PairsDrawn();
        if ((pairs == 0 && !s_Swapped) || !Plausible(layout))
            return;
        const auto root = Read<std::uintptr_t>(layout + 0x18);
        if (!Plausible(root) || !Plausible(Read<std::uintptr_t>(root)))
            return;
        s_Swapped = pairs != 0;
        int found = 0, swapped = 0;
        for (const char* guide : { "Pa_Guide_00", "Pa_Guide_01", "Pa_Guide_02", "Pa_Guide_03", "Pa_Guide_04" }) {
            const auto part = FindPane(root, guide);
            for (int n = 0; part != 0 && n < 2; n++) {
                const auto box = FindPane(part, n == 0 ? "T_Icon_00" : "T_Icon_01");
                if (box == 0 || Read<std::uintptr_t>(box) != Base() + TextVtable || Read<std::uint16_t>(box + 0x11a) != 1)
                    continue;
                const auto text = Read<std::uintptr_t>(box + 0xe0);
                if (text < 0x10000 || (text & 1) != 0)
                    continue;
                found++;
                const char16_t old = Read<char16_t>(text);
                char16_t sign = old;
                for (int i = 0; i < 2; i++)
                    if (const bool on = (pairs >> i & 1) != 0; sign == (on ? Plain[i] : icon_rules::PairSigns[i])) {
                        sign = on ? icon_rules::PairSigns[i] : Plain[i];
                        break;
                    }
                if (sign != old) {
                    PutText(box, &sign, 1);
                    swapped++;
                }
                const bool pair = sign == icon_rules::PairSigns[0] || sign == icon_rules::PairSigns[1];
                const float scale = n == 0 ? 1.0f : 1.2f, x = n == 0 ? 0.0f : 64.0f;
                Put(box, 0x30, x + (pair ? icon_rules::PairAside * scale : 0.0f));
                Put(box, 0x48, scale * (pair ? icon_rules::PairScale : 1.0f));
                Put(box, 0x4c, scale * (pair ? icon_rules::PairScale : 1.0f));
            }
        }
        if (!s_Told && pairs != 0) {
            s_Told = true;
            Logging.Log("[botw-coop] knopplaatjes : hulpbalk, %d tekens gevonden, %d met een muisknop erbij", found, swapped);
        }
    }

    void AddFile(std::uintptr_t file) {
        if (s_FileCount < MaxFiles && Pixels(file, 0) != 0)
            s_Files[s_FileCount++] = file;
    }

    void Check() {
        for (int f = 0; f < s_FileCount; f++)
            for (int n = 0; n < draw::Sheets; n++)
                if (auto& placed = s_Placed[f][n]; placed.m_Bank != nullptr)
                    if (const auto pixels = Pixels(s_Files[f], n); pixels != 0 && Sample(pixels, n) != placed.m_Sample)
                        placed = {};
    }

    void Tick(const Set& want, bool keys, const Set& pad, const Set& keySet, std::uint64_t until) {
        /* Eerst bewaren wat er van het spel stond ; we schreven er dan nog nooit in. */
        if (s_FileCount == 0 || !WorkAll(s_Old, until) || s_Old.m_Failed)
            return;
        if (const auto device = rules::DeviceOf(pad, false); device != s_PadDevice) {
            s_PadDevice = device;
            Reset(s_Pad);
        }
        if (!(keySet == s_KeySet)) {
            s_KeySet = keySet;
            Reset(s_Keys);
            Reset(s_Board);
        }
        s_Board.m_First = draw::Views;
        if (const auto turn = s_LabelTurn.load(std::memory_order_acquire); turn != s_BoardTurn) {
            key_board::Labels labels;
            {
                const Locked locked;
                labels = s_Labels;
                s_BoardTurn = s_LabelTurn.load(std::memory_order_relaxed);
            }
            if (!(labels == s_BoardLabels)) {
                s_BoardLabels = labels;
                Reset(s_Board);
            }
        }
        auto device = rules::DeviceOf(want, keys);
        Bank& bank = device == Device::Keys ? s_Keys : device == Device::Xbox || device == Device::PlayStation ? s_Pad : s_Old;
        const bool board = device == Device::Keys;
        if (!(board ? WorkKeys(until) : WorkAll(bank, until)))
            return;
        const bool failed = bank.m_Failed || (board && s_Board.m_Failed);
        if (failed)
            device = Device::Game;
        for (int f = 0; f < s_FileCount; f++)
            for (int n = 0; n < draw::Sheets; n++)
                Place(f, n, failed ? s_Old : board && n >= draw::Views ? s_Board : bank);
        {
            const Locked locked;
            if (static std::uint32_t s_Told = 0; board && !failed && s_Told != s_Board.m_Turn) {
                s_Told = s_Board.m_Turn;
                s_Sheet.Fill(s_Plan, s_KeySet);
                s_SheetTurn.fetch_add(1, std::memory_order_release);
            }
            if (device != s_Device || !(want == s_Set)) {
                s_Device = device;
                s_Set = want;
                s_Changed = true;
            }
        }
        /* Daarna het andere apparaat, voor als hij wisselt. */
        if (&bank != &s_Keys && keySet.m_Known)
            WorkKeys(until);
        else if (&bank != &s_Pad && (s_PadDevice == Device::Xbox || s_PadDevice == Device::PlayStation))
            WorkAll(s_Pad, until);
    }

    void OnFrame() {
        if (!s_Changed.load(std::memory_order_relaxed))
            return;
        const Locked locked;
        s_Changed = false;
        for (auto& tip : s_Tips)
            if (tip.m_Object != 0) {
                if (Alive(tip))
                    Apply(tip);
                else
                    tip = {};
            }
    }

#ifdef COOP_REMOTE_PAD
    bool DebugCommand(int code) {
        constexpr std::uintptr_t OpenTip = 0x13e9314, File = 0x1db1260, Labels = 0x1db1090;
        if (code < 0 || code > Kinds)
            return false;
        Logging.Log("[botw-coop] knopplaatjes (test) : uitleg %d", code);
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uint32_t)>(Base() + OpenTip)(0, Base() + File,
            Base() + Labels + 16 * static_cast<std::uintptr_t>(code < Kinds ? code : 0), static_cast<std::uint32_t>(code));
        return true;
    }
#endif

}
