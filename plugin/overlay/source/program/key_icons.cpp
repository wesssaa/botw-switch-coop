#include "key_icons.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "icon_memory.hpp"
#include "icon_rules.hpp"
#include "icon_words.hpp"
#include "key_command.hpp"
#include "key_tips.hpp"
#include "menu_give.hpp"
#include "mouse_input.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>
#include <cstring>

namespace coop::key_icons {

    namespace rules = coop::icon_rules;

    using icon_memory::FindPixels;
    using icon_memory::Follow;
    using icon_memory::Get;
    using icon_memory::Magic;

    namespace {

        /*
         * Adressen in main van BotW 1.9.0, gelezen in dumps/main_1.9.0.bin op 2026-12-27.
         *
         * Geladen layouts : *(*(main+0x1e56238) + 0xa0) is een lijst (kop +0x8, eerste +0x10, plaats van de schakel in een blad +0x1c ;
         *   zo loopt main+0x13e1980 er doorheen). Per layout : naam +0x40, plaatjes +0x98 (BNTX, main+0x13e1d08).
         * Schermen : *(main+0x1e374b8), aantal +0x28, lijst +0x30 (main+0x13e2178). Scherm : layout +0x30, daarvan het bovenste vlak +0x18.
         * Vlak : kinderen in een kring, kop +0x20, eerste +0x28, schakel in een kind +0x8 (main+0x27528). Tekstvak : lettertype +0xf8.
         * Lettertype : bestand (FFNT) +0x18, plaatjes +0x30 (BNTX, main+0x20e0c).
         *
         * Het spel laat de grafische kaart beide plaatjes rechtstreeks uit dit geheugen lezen (main+0x13e1d38 en 0x20e70 : geheugen voor
         * processor en grafische kaart samen). Ryujinx ziet het als wij erin schrijven en laadt het plaatje opnieuw.
         */
        constexpr std::uintptr_t Layouts = 0x1e56238, Screens = 0x1e374b8, TextBoxVtable = 0x1d0e878;
        constexpr std::uint32_t FormatR8 = 0x0201, FormatBc4 = 0x1d01;
        constexpr int MaxFiles = 3, MaxPanes = 6000;

        std::uintptr_t Base() { return exl::util::GetMainModuleInfo().m_Total.m_Start; }

        std::uintptr_t FontPixels(std::uintptr_t file) {
            std::uint32_t hint = 0;
            return FindPixels(file, nullptr, hint, FormatBc4, rules::SheetW, rules::SheetH, 4, rules::SheetBytes);
        }
        std::uintptr_t BigPixels(std::uintptr_t file, int n) {
            static std::uint32_t s_Hints[rules::BigCount] = {};
            return FindPixels(file, rules::BigNames[n], s_Hints[n], FormatR8, rules::BigSize, rules::BigSize, 3, rules::BigBytes);
        }

        /* ---- Wat er geladen is ---- */

        std::uintptr_t s_Files[MaxFiles] = {};   /* BNTX met de grote plaatjes */
        int s_FileCount = 0;
        std::uintptr_t s_Fonts[MaxFiles] = {};   /* BNTX van het lettertype met de knoptekens */
        int s_FontCount = 0;

        bool Add(std::uintptr_t (&list)[MaxFiles], int& count, std::uintptr_t file, const char* what) {
            for (int i = 0; i < count; i++)
                if (list[i] == file)
                    return false;
            if (count == MaxFiles)
                return false;
            list[count++] = file;
            Logging.Log("[botw-coop] knopplaatjes : %s gevonden (%d)", what, count);
            return true;
        }

        void FindFiles() {
            const auto owner = Follow(Follow(Base() + Layouts) + 0xa0);
            std::int32_t link = 0;
            if (owner == 0 || !Get(owner + 0x1c, link) || link < 0 || link > 0x200)
                return;
            const auto head = owner + 8;
            auto at = Follow(owner + 0x10);
            for (int i = 0; at != 0 && at != head && i < 256; i++, at = Follow(at + 8)) {
                const auto file = Follow(at - static_cast<std::uintptr_t>(link) + 0x98);
                if (file != 0 && BigPixels(file, 0) != 0 && Add(s_Files, s_FileCount, file, "grote plaatjes"))
                    key_tips::AddFile(file);
            }
        }

        /* Alleen lezen ; een vlak dat net weggaat, kost hooguit een ronde. Alles wat we vinden, wordt voor het schrijven nog eens bekeken. */
        void FindFonts() {
            const auto owner = Follow(Base() + Screens);
            std::uint32_t screens = 0;
            const auto list = Follow(owner + 0x30);
            if (owner == 0 || list == 0 || !Get(owner + 0x28, screens) || screens > 512)
                return;
            int panes = 0;
            for (std::uint32_t n = 0; n < screens && panes < MaxPanes; n++) {
                const auto root = Follow(Follow(Follow(list + 8 * n) + 0x30) + 0x18);
                if (root == 0)
                    continue;
                std::uintptr_t stack[24] = { root };
                std::uintptr_t next[24] = { Follow(root + 0x28) };
                for (int depth = 0; depth >= 0 && panes < MaxPanes;) {
                    const auto at = next[depth];
                    if (at == 0 || at == stack[depth] + 0x20) {
                        depth--;
                        continue;
                    }
                    next[depth] = Follow(at + 8);
                    const auto pane = at - 8;
                    panes++;
                    if (Follow(pane) == Base() + TextBoxVtable) {
                        const auto font = Follow(pane + 0xf8);
                        const auto file = Follow(font + 0x30);
                        if (font != 0 && file != 0 && Magic(Follow(font + 0x18), "FFNT") && FontPixels(file) != 0) {
                            Add(s_Fonts, s_FontCount, file, "lettertype");
                            return;
                        }
                    }
                    if (depth + 1 < 24) {
                        depth++;
                        stack[depth] = pane;
                        next[depth] = Follow(pane + 0x28);
                    }
                }
            }
        }

        /* ---- Welke bladzijde van het pauzemenu ---- */

        /* PauseMenu_00 : de bladzijden hangen in N_Slide_01 (tas) en N_Slide_02 (Systeem) onder het bovenste vlak. Vlak : plaats +0x30, vlaggen
           +0x58 (bit 0 zichtbaar), dekking +0x59, naam +0xb8. Alleen lezen. Nog niet in het spel gezien ; klopt het niet, dan houdt Systeem
           het wiel bij de camera nadat de tas open was. */
        rules::Page PageOf(std::uintptr_t pane) {
            rules::Page page;
            std::uint8_t flags = 0, alpha = 0;
            page.m_Found = Get(pane + 0x30, page.m_X) && Get(pane + 0x58, flags) && Get(pane + 0x59, alpha);
            page.m_Visible = (flags & 1) != 0 && alpha != 0;
            return page;
        }

        bool SystemPage() {
            const auto owner = Follow(Base() + Screens);
            std::uint32_t screens = 0;
            const auto list = Follow(owner + 0x30);
            if (owner == 0 || list == 0 || !Get(owner + 0x28, screens) || screens > 512)
                return false;
            for (std::uint32_t n = 0; n < screens; n++) {
                const auto root = Follow(Follow(Follow(list + 8 * n) + 0x30) + 0x18);
                if (root == 0)
                    continue;
                rules::Page bag, system;
                auto at = Follow(root + 0x28);
                for (int i = 0; at != 0 && at != root + 0x20 && i < 12; i++, at = Follow(at + 8)) {
                    char name[12] = {};
                    if (!coop::game::CanReadMemory(at - 8 + 0xb8, sizeof(name)))
                        break;
                    std::memcpy(name, reinterpret_cast<const void*>(at - 8 + 0xb8), sizeof(name) - 1);
                    if (std::strcmp(name, "N_Slide_01") == 0)
                        bag = PageOf(at - 8);
                    else if (std::strcmp(name, "N_Slide_02") == 0)
                        system = PageOf(at - 8);
                }
                if (!bag.m_Found || !system.m_Found)
                    continue;
                const bool on = rules::OnSystem(bag, system);
                static int s_Was = -1, s_Logs = 0;
                if (on != (s_Was == 1) && s_Logs++ < 40)
                    Logging.Log("[botw-coop] knopplaatjes : menu, %s (tas %d op %d, systeem %d op %d)", on ? "Systeem" : "tas of opdrachten", bag.m_Visible,
                        static_cast<int>(bag.m_X), system.m_Visible, static_cast<int>(system.m_X));
                s_Was = on;
                return on;
            }
            return false;
        }

        /* Waar de rechterstick nu voor is. */
        rules::Place PlaceNow(std::uint64_t now) {
            static std::uint64_t s_Ms = 0;
            static rules::Place s_Place = rules::Place::Play;
            if (now - s_Ms < 100)
                return s_Place;
            s_Ms = now;
            const auto screen = coop::mouse_input::InView();
            /* Met een keuzemenu open telt de tas niet meer mee (g_BagMs) : dan blijft het zoals het was, tot Systeem in beeld komt. */
            const bool bag = screen == coop::mouse::Screen::Menu
                && (now < coop::menu_give::g_BagMs.load(std::memory_order_relaxed) + 300 || (s_Place == rules::Place::Bag && !SystemPage()));
            s_Place = screen == coop::mouse::Screen::Map ? rules::Place::Map : bag ? rules::Place::Bag
                : screen == coop::mouse::Screen::Menu ? rules::Place::System : rules::Place::Play;
            return s_Place;
        }

        /* ---- Tekenen en terugzetten ---- */

        alignas(8) std::uint8_t s_BigOld[rules::BigCount][rules::BigBytes];   /* zoals het spel ze had */
        bool s_BigSaved[rules::BigCount] = {};
        alignas(8) std::uint8_t s_SheetOld[rules::SheetBytes];
        bool s_SheetSaved = false;
        /* Zoals ze horen te zijn : een voor de controller, een voor het toetsenbord, een voor het toetsenbord in een menu en een voor de situatie (motor, paard). Ze worden vooruit getekend, met een beetje tegelijk :
           in het spel kostte alles achter elkaar bijna een seconde (speltest 27-12-2026). Wisselen is dan alleen nog kopieren. */
        struct Sheets {
            alignas(8) std::uint8_t m_Big[rules::BigCount][rules::BigBytes];
            alignas(8) std::uint8_t m_Sheet[rules::SheetBytes];
            rules::Set m_Set;
            unsigned m_Saved = 0;        /* welke plaatjes van het spel er toen al waren */
            int m_Slot = 0, m_Row = 0;   /* zo ver zijn we */
            icon_draw::IconScene m_Scene;   /* wat we nu tekenen */
            std::uint64_t m_Us = 0, m_StartMs = 0;
            bool m_Ready = false;
        };
        Sheets s_Sheets[4];

        unsigned Saved() {
            unsigned saved = s_SheetSaved ? 1u << rules::BigCount : 0;
            for (int n = 0; n < rules::BigCount; n++)
                saved |= s_BigSaved[n] ? 1u << n : 0;
            return saved;
        }

        int Own(const rules::Set& set) {
            int own = 0;
            for (const auto& icon : set.m_Icons)
                own += icon.m_Frame != rules::Frame::None;
            return own;
        }

        void DrawBigRow(Sheets& s, const rules::Icon& icon, int n, int y) {
            if (y == 0)
                rules::DrawBig(s.m_Scene, icon);
            std::uint8_t row[rules::BigSize];
            icon_draw::IconRow(s.m_Scene, y, rules::BigSize, row);
            for (int x = 0; x < rules::BigSize; x++)
                s.m_Big[n][rules::BigAddress(x, y)] = row[x];
        }

        /* Een rij blokken van een teken. Rij van het blad is SheetH - 1 - y : elk blok dat de cel raakt lezen, onze punten erin, en terug. */
        void DrawCellRow(Sheets& s, const rules::Icon& icon, int cell, int row) {
            if (row == 0)
                rules::DrawCell(s.m_Scene, icon, cell);
            const auto place = rules::CellPlace(cell);
            const int left = place.m_X / 4, right = (place.m_X + rules::Cell - 1) / 4;
            const int by = (rules::SheetH - place.m_Y - rules::Cell) / 4 + row, bottom = (rules::SheetH - 1 - place.m_Y) / 4;
            if (by > bottom)
                return;
            std::uint8_t lines[4][rules::Cell];
            bool in[4], all = true;   /* ligt deze rij van de blokken in de cel ? */
            for (int i = 0; i < 4; i++) {
                const int y = rules::SheetH - 1 - (by * 4 + i) - place.m_Y;
                in[i] = y >= 0 && y < rules::Cell;
                all = all && in[i];
                if (in[i])
                    icon_draw::IconRow(s.m_Scene, y, rules::Cell, lines[i]);
            }
            for (int bx = left; bx <= right; bx++) {
                auto* block = s.m_Sheet + rules::SheetAddress(bx, by);
                const int x = bx * 4 - place.m_X;
                std::uint8_t level[16];
                if (!all || x < 0 || x + 3 >= rules::Cell)
                    rules::DecodeBlock(block, level);
                for (int i = 0; i < 16; i++)
                    if (in[i / 4] && x + i % 4 >= 0 && x + i % 4 < rules::Cell)
                        level[i] = lines[i / 4][x + i % 4];
                rules::EncodeBlock(level, block);
            }
        }

        /* Verder tekenen tot `until` (us). true : klaar. */
        bool Prepare(Sheets& s, const rules::Set& set, const char* what, std::uint64_t until) {
            constexpr int CellRows = rules::Cell / 4 + 2, Rows = rules::BigSize + 2 * CellRows;
            const auto start = coop::clock::NowUs();
            if (const unsigned saved = Saved(); !(s.m_Set == set) || s.m_Saved != saved) {
                std::memcpy(s.m_Big, s_BigOld, sizeof(s.m_Big));
                std::memcpy(s.m_Sheet, s_SheetOld, sizeof(s.m_Sheet));
                s.m_Set = set;
                s.m_Saved = saved;
                s.m_Slot = s.m_Row = 0;
                s.m_Us = 0;
                s.m_StartMs = coop::clock::NowMs();
                s.m_Ready = false;
            }
            if (s.m_Ready)
                return true;
            for (; s.m_Slot < rules::Count; s.m_Slot++, s.m_Row = 0) {
                const auto& icon = s.m_Set.m_Icons[s.m_Slot];
                const auto& name = rules::Names[s.m_Slot];
                if (icon.m_Frame == rules::Frame::None)
                    continue;
                for (; s.m_Row < Rows; s.m_Row++) {
                    if (coop::clock::NowUs() >= until) {
                        s.m_Us += coop::clock::NowUs() - start;
                        return false;
                    }
                    if (s.m_Row < rules::BigSize) {
                        if (name.m_Big >= 0 && s_BigSaved[name.m_Big])
                            DrawBigRow(s, icon, name.m_Big, s.m_Row);
                        else
                            s.m_Row = rules::BigSize - 1;   /* geen groot plaatje */
                    } else if (const int row = s.m_Row - rules::BigSize, cell = name.m_Cells[row / CellRows]; cell >= 0 && s_SheetSaved)
                        DrawCellRow(s, icon, cell, row % CellRows);
                }
            }
            s.m_Us += coop::clock::NowUs() - start;
            s.m_Ready = true;
            Logging.Log("[botw-coop] knopplaatjes : %s klaargezet, %d plaatjes, %lu us rekenen, klaar na %lu ms", what, Own(s.m_Set),
                static_cast<unsigned long>(s.m_Us), static_cast<unsigned long>(coop::clock::NowMs() - s.m_StartMs));
            return true;
        }

        /* Alleen de stukken die anders zijn : elke bladzijde waar we in schrijven, laadt Ryujinx opnieuw. */
        int Put(std::uintptr_t to, const std::uint8_t* from, std::size_t size) {
            int changed = 0;
            for (std::size_t at = 0; at < size; at += 512)
                if (std::memcmp(reinterpret_cast<const void*>(to + at), from + at, 512) != 0) {
                    std::memcpy(reinterpret_cast<void*>(to + at), from + at, 512);
                    changed++;
                }
            return changed;
        }

        /* Eerst de plaatjes van het spel bewaren ; we schreven er dan nog nooit in. */
        void Save() {
            for (int f = 0; f < s_FileCount; f++)
                for (int n = 0; n < rules::BigCount; n++)
                    if (const auto pixels = s_BigSaved[n] ? 0 : BigPixels(s_Files[f], n); pixels != 0) {
                        std::memcpy(s_BigOld[n], reinterpret_cast<const void*>(pixels), rules::BigBytes);
                        s_BigSaved[n] = true;
                    }
            if (const auto pixels = s_SheetSaved || s_FontCount == 0 ? 0 : FontPixels(s_Fonts[0]); pixels != 0) {
                std::memcpy(s_SheetOld, reinterpret_cast<const void*>(pixels), rules::SheetBytes);
                s_SheetSaved = true;
            }
        }

        int PutAll(const Sheets& s) {
            int changed = 0;
            for (int f = 0; f < s_FileCount; f++)
                for (int n = 0; n < rules::BigCount; n++)
                    if (const auto pixels = s_BigSaved[n] ? BigPixels(s_Files[f], n) : 0; pixels != 0)
                        changed += Put(pixels, s.m_Big[n], rules::BigBytes);
            for (int f = 0; f < s_FontCount; f++)
                if (const auto pixels = s_SheetSaved ? FontPixels(s_Fonts[f]) : 0; pixels != 0)
                    changed += Put(pixels, s.m_Sheet, rules::SheetBytes);
            return changed;
        }

        rules::Book s_Book;
        rules::State& s_State = s_Book.m_Main;
        rules::Set s_Drawn;             /* wat er nu getekend is ; m_Known false : nog nooit iets */
        std::atomic<int> s_Pairs { 0 };
        bool s_Fresh = false;
        bool s_Check = false;           /* kijken of het spel zijn eigen plaatjes terugzette */
        std::uint64_t s_LookMs = 0;

        rules::Active s_Active;
        std::atomic<std::uint64_t> s_PressMs { 0 };   /* laatste keer dat er op de controller van Ryujinx iets ingedrukt was */

        /* Voor onze eigen teksten, op elke draad. Een nieuwe komt in het vak dat niemand leest ; wisselen kan hooguit elke 150 ms. */
        rules::Set s_Shared[2];
        std::atomic<int> s_SharedAt { 0 };

        void Share(const rules::Set& set) {
            const int at = s_SharedAt.load(std::memory_order_relaxed);
            if (s_Shared[at] == set)
                return;
            s_Shared[1 - at] = set;
            s_SharedAt.store(1 - at, std::memory_order_release);
            key_command::Set(rules::DiamondOf(set));
        }

    }

    bool Line(const char* line, const char* end) {
        if (!s_Book.Parse(line, end))
            return false;
        if (line[0] == 'I')
            s_Fresh = true;
        else if (s_State.m_Down)
            s_Active.Key(coop::clock::NowMs());
        return true;
    }

    int PairsDrawn() { return s_Pairs.load(std::memory_order_acquire); }

    void Lost() { s_State.m_Down = false; }

    void Pressed() { s_PressMs.store(coop::clock::NowMs(), std::memory_order_relaxed); }

    void Fill(const char* text, char* out, std::size_t cap) {
        icon_words::Fill(text, s_Shared[s_SharedAt.load(std::memory_order_acquire)], coop::config::g_English, out, cap);
    }
    void FillPages(const char* text, int lineChars, int pageLines, char* out, std::size_t cap) {
        icon_words::FillPages(text, s_Shared[s_SharedAt.load(std::memory_order_acquire)], coop::config::g_English, lineChars, pageLines, out, cap);
    }

    void Tick() {
        const auto now = coop::clock::NowMs();
        s_Active.Step(s_State.m_Down, s_PressMs.load(std::memory_order_relaxed), now);
        const auto& want = rules::Wanted(s_State, s_Active);
        if (!coop::game::IsSupported() || !want.m_Known)
            return;
        /* In een situatie met eigen toetsen (motor, paard) horen er andere plaatjes bij ; in een menu weer de gewone. */
        const bool keys = &want == &s_State.m_Keys;
        const auto situation = keys ? coop::mouse_input::Situation() : coop::situation::Kind::Normal, under = keys ? coop::mouse_input::Under() : situation;
        const rules::Set& shown = keys ? s_Book.For(situation) : want;
        const rules::Set& ride = keys ? s_Book.For(under) : want;
        const bool own = &shown != &want;
        Share(shown);
        if (s_Fresh || now - s_LookMs >= 1000) {
            s_Fresh = false;
            s_LookMs = now;
            FindFiles();
            if (s_FontCount == 0)
                FindFonts();
            Save();
            s_Check = true;
        }
        if (Saved() == 0)
            return;
        /* Deze ronde komt elke 20 ms. Wat nu nodig is, gaat voor en mag een kwart van de tijd kosten ; het andere apparaat een tiende. */
        const auto begin = coop::clock::NowUs();
        const auto place = keys ? PlaceNow(now) : rules::Place::Play;
        static rules::Set s_Show;   /* want, maar met de rechterstick zoals hij op dit scherm werkt */
        s_Show = own ? shown : keys ? rules::InMenu(want, place) : want;
        if (&ride != &want && !own && place == rules::Place::System && SystemPage())
            s_Show = rules::WhileRiding(ride, s_Show);
        const bool menu = !own && !(s_Show == want);
        auto& sheets = s_Sheets[own ? 3 : menu ? 2 : keys];
        if (!Prepare(sheets, s_Show, own ? coop::situation::Names[static_cast<int>(situation)] : menu ? "toetsenbord in een menu" : keys ? "toetsenbord" : "controller", begin + 5000))
            return;
        const auto until = begin + 2000;
        const auto& other = keys ? s_State.m_Pad : s_State.m_Keys;
        if (other.m_Known)
            Prepare(s_Sheets[!keys], other, keys ? "controller" : "toetsenbord", until);
        if (keys && (menu || own))
            Prepare(s_Sheets[1], want, "toetsenbord", until);
        else if (const auto bag = keys ? rules::InMenu(want, rules::Place::Bag) : want; keys && !(bag == want))
            Prepare(s_Sheets[2], bag, "toetsenbord in een menu", until);
        /* De laatste situatie vast klaar, en voor de eerste keer die van de motor : opstappen is dan alleen nog kopieren. */
        static auto s_Next = coop::situation::Kind::Motor;
        if (under != coop::situation::Kind::Normal)
            s_Next = under;
        if (const auto& next = s_Book.For(s_Next); keys && &next != &want)
            Prepare(s_Sheets[3], next, coop::situation::Names[static_cast<int>(s_Next)], until);
        if (s_Check)
            key_tips::Check();
        key_tips::Tick(ride, keys, s_State.m_Pad, keys ? ride : s_State.m_Keys, begin + 4000);
        const bool swap = !(s_Drawn == s_Show);
        if (!swap && !s_Check)
            return;
        s_Check = false;
        const auto t0 = coop::clock::NowUs();
        const int pairs = s_FontCount != 0 ? rules::PairMask(s_Show) : 0;
        s_Pairs.store(s_Pairs.load(std::memory_order_relaxed) & pairs, std::memory_order_release);   /* wat weggaat eerst uit de balk */
        const int changed = PutAll(sheets);
        s_Pairs.store(pairs, std::memory_order_release);
        if (swap) {
            s_Drawn = s_Show;
            Logging.Log("[botw-coop] knopplaatjes : %d eigen, %d stukken geschreven, %lu us, grote %d, lettertype %d", Own(s_Show), changed,
                static_cast<unsigned long>(coop::clock::NowUs() - t0), s_FileCount, s_FontCount);
        } else if (changed != 0)
            Logging.Log("[botw-coop] knopplaatjes : het spel laadde ze opnieuw, %d stukken terug", changed);
    }

}
