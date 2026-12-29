#include "minigame_menu.hpp"

#include "clip_text.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "give_count.hpp"
#include "host_wait.hpp"
#include "key_icons.hpp"
#include "key_tips.hpp"
#include "minigame.hpp"
#include "minigame_menu_rules.hpp"
#include "minigame_track.hpp"
#include "mouse_input.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "players.hpp"
#include "saves.hpp"
#include "tpa.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>
#include <cstdio>
#include <cstring>

using coop::config::Tr;

namespace coop::minigame_menu {

    namespace rules = coop::minigame_menu_rules;

    namespace {

        /*
         * Adressen in main van BotW 1.9.0, gelezen in dumps/main_1.9.0.bin op 2026-12-26 (nog niet in het spel gezien).
         *
         * Bladzijde "Systeem" van het pauzemenu : PaPauseSave_00.bflyt, vtable main+0x1ce1f48, draad van het menu.
         *   Knoppen (PaCommonBtnThin_00) hebben een id op +0x44 : 0x4d Opslaan, 0x4e Laden, 0x4f Opties, 0x50, 0x51, 0x52.
         *   Vakken van de vtable : +0xc0 opzetten(blad, heap) = 0xdceb74 ; +0xc8 elk beeld = 0xdcf094 ; +0x138 gekozen(blad, knop)
         *   = 0xdcfbe8, die een onbekend id gewoon overslaat.
         * Het spel maakt op een Switch 2 zelf een zevende knop bij (0xdcece0 : "Nintendo Switch 2 Edition", id 0x53, wijzer op +0x160,
         * zijn animatie "New" op +0x1c0). Op een gewone Switch is +0x280 nul en blijven die twee vakken leeg. Wij volgen precies
         * datzelfde recept met een eigen id. Omdat onze knop op +0x160 staat, zet het spel hem zelf mee weg en terug als een venster
         * opengaat (0xdd00e4) en maakt het ruimte voor een zevende regel (0xdce6a8).
         */
        constexpr std::uintptr_t PageVtable = 0x1ce1f48, PageSetup = 0xdceb74, PageCalc = 0xdcf094, PageDecide = 0xdcfbe8;
        constexpr std::uintptr_t SlotSetup = 0xc0, SlotCalc = 0xc8, SlotDecide = 0x138;
        constexpr std::uintptr_t FindButton = 0x13eb638;      /* (blad, id) */
        constexpr std::uintptr_t Allocate = 0xe8c250;         /* (grootte, heap, uitlijning) */
        constexpr std::uintptr_t CopyPane = 0x26fa0, NamePane = 0x26c40, AppendPane = 0x27364;
        constexpr std::uintptr_t CopyLayout = 0xf6117c;       /* (nieuw, bron, naam, 0) */
        constexpr std::uintptr_t MakeButton = 0xf55bf8;       /* (nieuw, bronknop of 0, layout, heap) */
        constexpr std::uintptr_t SelectButtonType = 0xdd0c04; /* () -> typegegevens */
        constexpr std::uintptr_t AddToScreen = 0xe44e9c;      /* (scherm, knop) */
        constexpr std::uintptr_t FindAnimation = 0xf612e4;    /* (layout, naam, 0) */
        constexpr std::uintptr_t IsGreyed = 0xf52dac;         /* (knop) */
        constexpr std::uintptr_t SetText = 0xf67384;          /* (tekstvak, { tekst, lengte }, 0) */
        constexpr std::uintptr_t TextBoxVtable = 0x1d0e878;   /* tekst op +0xe0, lengte +0x11a */
        /* Tekstvak : +0x118 ruimte in tekens (een langere tekst wordt afgekapt), +0x100 lettergrootte (breed, hoog), +0x50 breedte. Het
           spel geeft een vak zo veel ruimte als zijn eigen tekst nodig heeft ("Save" : 4). Meer ruimte vraagt het zelf ook, op deze
           bladzijde bij zijn zevende knop (0xdcef08) : vak 0xe8 van de vtable (grafisch apparaat, tekens). */
        constexpr std::uintptr_t SetFontSize = 0x31c2c, SlotGrow = 0xe8, Graphics = 0x1e34748;
        constexpr int TextRoom = 0x40;
        constexpr std::uint32_t FirstId = 0x4d, SaveId = 0x4d, MiniId = 0x54;
        /* Onze knop staat op het scherm onder Laden. */
        constexpr std::uint32_t RowIds[] = { 0x4d, 0x4e, MiniId, 0x4f, 0x50, 0x51, 0x52 };
        constexpr int MaxRows = sizeof(RowIds) / sizeof(RowIds[0]);

        /* Hoogte van de groepen knoppen. Het spel zet de zevende onder de rest ; de gebruiker wil hem onder Laden. Regels 62 uit
           elkaar : Opslaan 175, Laden 113, Minigames 51, dan een kleine ruimte en de rest van -48 tot -234. */
        constexpr float MiniY = 178.0f, GroupY = 17.0f, DlcY = -45.0f;
        constexpr float ListUp = 37.0f;   /* in onze lijst sluiten de regels onder de onze aan : geen ruimte ertussen */

        std::uintptr_t Base() { return exl::util::GetMainModuleInfo().m_Total.m_Start; }

        bool Plausible(std::uintptr_t p) { return p >= 0x10000 && (p & 7) == 0 && p < (1ull << 48); }

        template <typename T>
        T Read(std::uintptr_t address) { return *reinterpret_cast<const T*>(address); }

        template <typename T>
        void Write(std::uintptr_t address, T value) { *reinterpret_cast<T*>(address) = value; }

        template <typename R, typename... Args>
        R Call(std::uintptr_t function, Args... args) { return reinterpret_cast<R (*)(Args...)>(Base() + function)(args...); }

        template <typename R, typename... Args>
        R Virtual(std::uintptr_t object, std::uintptr_t slot, Args... args) {
            return reinterpret_cast<R (*)(std::uintptr_t, Args...)>(Read<std::uintptr_t>(Read<std::uintptr_t>(object) + slot))(object, args...);
        }

        std::uintptr_t LayoutRoot(std::uintptr_t owner) {
            const auto layout = Read<std::uintptr_t>(owner + 0x20);
            const auto root = Plausible(layout) ? Read<std::uintptr_t>(layout + 0x18) : 0;
            return Plausible(root) ? root : 0;
        }

        std::uintptr_t FindPane(std::uintptr_t root, const char* name) {
            const auto pane = root != 0 ? Virtual<std::uintptr_t>(root, 0x60, name, true) : 0;
            return Plausible(pane) ? pane : 0;
        }

        /* ---- Speldraad <-> draad van het menu ---- */

        enum class Wish : int { None, Start, StartTogether, Restart, Checkpoint, Leave };
        enum class Reply : int { None, Yes, No };
        std::atomic<int> s_Wish { 0 };               /* Wish * 1000 + minigame */
        std::atomic<Reply> s_Reply { Reply::None };
        std::atomic<const char*> s_Refusal { "" };
        std::atomic<rules::Block> s_Block { rules::Block::None };
        std::atomic<std::uint64_t> s_PageMs { 0 };   /* het systeemmenu liep nog */

        /* Padlezing. */
        std::atomic<std::uint64_t> s_ListMs { 0 };   /* onze lijst liep nog ; anders krijgt het spel zijn knoppen terug */
        std::atomic<std::uint64_t> s_CloseMs { 0 };  /* vanaf dan even B */
        std::atomic<bool> s_Back { false };

        /* ---- Bladzijde ---- */

        enum class View : int { Closed, List, Detail, Play, Result };

        struct Row {
            std::uintptr_t m_Button = 0, m_Text = 0;
            std::uintptr_t m_Dim = 0;    /* T_Btn_01 : de tekst als de knop grijs is, van het spel zelf bijna onzichtbaar (dekking 8) */
            char16_t m_DimLabel[48] = {};
            int m_DimLength = 0;
            std::uint8_t m_DimAlpha = 0;
            char16_t m_Label[48] = {};   /* tekst van het spel */
            int m_Length = 0;
            bool m_Grey = false, m_Hidden = false;
            float m_Font[2] = {};        /* lettergrootte van het spel */
        };

        std::uintptr_t s_Page = 0, s_Mini = 0;
        std::uintptr_t s_MiniPane = 0, s_GroupPane = 0, s_DlcPane = 0, s_TipsPane = 0;
        Row s_Rows[MaxRows];
        int s_RowCount = 0, s_MiniRow = -1;
        bool s_TipsHidden = false;
        int s_TitleRow = -1;             /* knop die nu de naam van het gekozen spel toont */
        unsigned s_TitlePanes = 0;       /* welke vlakken van die knop we verborgen */
        float s_TitleY = 0.0f;           /* zijn eigen hoogte */
        /* De druk op A die het spel koos, mag nooit ook de keuze eronder bevestigen. */
        std::atomic<std::uint32_t> s_Presses { 0 };
        std::uint32_t s_PressSeen = 0;
        std::uint64_t s_DetailMs = 0;
        View s_View = View::Closed;
        int s_ListPage = 0, s_Game = 0, s_GameRow = 0;
        bool s_Sure = false, s_Waiting = false;
        std::uint64_t s_CalcMs = 0, s_WaitMs = 0, s_RefusedMs = 0;
        char s_Help[96] = {};

        void Label(std::uintptr_t box, const char16_t* text, int length) {
            const struct {
                const char16_t* m_Text;
                std::int32_t m_Length;
            } string { text, length };
            Call<void>(SetText, box, static_cast<const void*>(&string), std::uintptr_t { 0 });
        }

        void Label(std::uintptr_t box, const char* text) {
            char16_t wide[32];
            const int length = rules::ToUtf16(text, wide, 32);
            Label(box, wide, length);
        }

        /* Op een regel van de lijst : past de tekst niet in de knop, dan smaller en even veel lager. */
        void Label(const Row& row, const char* text) {
            char16_t wide[48];
            const int length = rules::ToUtf16(text, wide, 48);
            const float fit = rules::Fit(wide, length, Read<float>(row.m_Text + 0x50));
            const float size[2] = { row.m_Font[0] * fit, row.m_Font[1] * fit };
            for (const auto box : { row.m_Text, row.m_Dim })
                if (box != 0) {
                    Call<void>(SetFontSize, box, static_cast<const void*>(size));
                    Label(box, wide, length);
                }
        }

        std::uintptr_t TextOf(std::uintptr_t button, const char* name = "T_Btn_00") {
            const auto box = FindPane(LayoutRoot(button), name);
            return box != 0 && Read<std::uintptr_t>(box) == Base() + TextBoxVtable ? box : 0;
        }

        void Move(std::uintptr_t pane, float y) {
            if (pane == 0 || Read<float>(pane + 0x34) == y)
                return;
            Write<float>(pane + 0x34, y);
            Write<std::uint8_t>(pane + 0x58, Read<std::uint8_t>(pane + 0x58) | 0x10);
        }

        void ShowPane(std::uintptr_t pane, bool visible) {
            const auto flags = Read<std::uint8_t>(pane + 0x58);
            Write<std::uint8_t>(pane + 0x58, static_cast<std::uint8_t>(visible ? flags | 1 : flags & ~1));
        }

        /* Waarom een knop niet te zien is ; nullptr : hij is te kiezen en geen van de groepen eromheen is verborgen (de knoppen voor
           de uitbreiding). De ouder van een pane staat op +0x18 (AppendPane, main+0x27384) ; +0x10 is zijn buurman in de lijst. */
        const char* WhyHidden(std::uintptr_t button) {
            if (!Plausible(button))
                return "bestaat niet";
            if ((Read<std::uint16_t>(button + 0x3a) & (1u << 4)) == 0)
                return "niet te kiezen";
            auto pane = LayoutRoot(button);
            if (pane == 0)
                return "geen layout";
            for (int i = 0; i < 8 && Plausible(pane); i++, pane = Read<std::uintptr_t>(pane + 0x18))
                if ((Read<std::uint8_t>(pane + 0x58) & 1) == 0)
                    return i == 0 ? "zelf verborgen" : "groep verborgen";
            return nullptr;
        }

        void Show(Row& row, bool visible) {
            row.m_Hidden = !visible;
            Virtual<void>(row.m_Button, 0x60, visible);
            if (const auto root = LayoutRoot(row.m_Button); root != 0)
                ShowPane(root, visible);
        }

        void Grey(std::uintptr_t button, bool grey) {
            if (Call<bool>(IsGreyed, button) != grey)
                Virtual<void>(button, 0x128, grey);
        }

        /* De cursor staat op deze knop (toestand 1 of 3, main+0xf53a3c). */
        bool Pointed(std::uintptr_t button) {
            const auto state = Read<std::uint8_t>(button + 0x38);
            return state == 1 || state == 3;
        }

        void Sound(const char* name) {
            if (const auto screen = Read<std::uintptr_t>(s_Page + 0x128); Plausible(screen))
                Virtual<void>(screen, 0x210, name);
        }

        /* Het plaatje met de besturing rechts hoort niet bij onze lijst. */
        void HideTips(bool hide) {
            if (s_TipsPane == 0 || (!hide && !s_TipsHidden))
                return;
            if (!hide || (Read<std::uint8_t>(s_TipsPane + 0x58) & 1) != 0)
                ShowPane(s_TipsPane, !hide);
            s_TipsHidden = hide;
        }

        /* Een knop als kop boven de keuze : alleen zijn tekst, zonder vlak en niet te kiezen. row -1 : weer een gewone knop. */
        constexpr const char* TitleHides[] = { "W_Base_01", "W_BaseLine_00", "W_Decide_00", "N_Loop_01", "N_Cursor_00" };
        constexpr float TitleUp = 58.0f;

        float WorldY(std::uintptr_t pane) {
            float y = 0.0f;
            for (int i = 0; i < 10 && Plausible(pane); i++, pane = Read<std::uintptr_t>(pane + 0x18))
                y += Read<float>(pane + 0x34);
            return y;
        }

        void PlaceTitle(int above) {
            if (s_TitleRow < 0)
                return;
            const auto root = LayoutRoot(s_Rows[s_TitleRow].m_Button), under = LayoutRoot(s_Rows[above].m_Button);
            Virtual<void>(s_Rows[s_TitleRow].m_Button, 0x60, false);
            if (root != 0 && under != 0)
                Move(root, WorldY(under) + TitleUp - (WorldY(root) - Read<float>(root + 0x34)));
        }

        void SetTitle(int row, int above) {
            const auto panes = [](std::uintptr_t root, auto&& each) {
                for (unsigned i = 0; i < sizeof(TitleHides) / sizeof(TitleHides[0]); i++)
                    if (const auto pane = FindPane(root, TitleHides[i]); pane != 0)
                        each(pane, 1u << i);
            };
            if (s_TitleRow >= 0) {
                const auto root = LayoutRoot(s_Rows[s_TitleRow].m_Button);
                panes(root, [](std::uintptr_t pane, unsigned bit) { if ((s_TitlePanes & bit) != 0) ShowPane(pane, true); });
                Move(root, s_TitleY);
            }
            s_TitleRow = row;
            s_TitlePanes = 0;
            const auto root = row >= 0 ? LayoutRoot(s_Rows[row].m_Button) : 0;
            if (root == 0) {
                s_TitleRow = -1;
                return;
            }
            s_TitleY = Read<float>(root + 0x34);
            panes(root, [](std::uintptr_t pane, unsigned bit) {
                if ((Read<std::uint8_t>(pane + 0x58) & 1) != 0) {
                    s_TitlePanes |= bit;
                    ShowPane(pane, false);
                }
            });
            PlaceTitle(above);
        }

        /* Ruimte voor onze teksten, een keer bij het opzetten van het menu (er is dan nog niets getekend). De tekst zelf blijft. */
        void GrowTexts() {
            const auto graphics = Read<std::uintptr_t>(Base() + Graphics);
            const auto device = Plausible(graphics) ? Read<std::uintptr_t>(graphics + 0x30) : 0;
            int done = 0;
            for (int i = 0; i < MaxRows * 2; i++) {
                const auto button = Call<std::uintptr_t>(FindButton, s_Page, RowIds[i / 2]);
                const auto box = Plausible(button) && LayoutRoot(button) != 0 ? TextOf(button, i % 2 == 0 ? "T_Btn_00" : "T_Btn_01") : 0;
                const auto text = box != 0 ? Read<std::uintptr_t>(box + 0xe0) : 0;
                char16_t label[TextRoom] = {};
                const int length = text != 0 ? Read<std::uint16_t>(box + 0x11a) : TextRoom;
                if (length >= TextRoom || !Plausible(device))
                    continue;
                std::memcpy(label, reinterpret_cast<const void*>(text), length * sizeof(char16_t));
                Virtual<void>(box, SlotGrow, device, std::uint32_t { TextRoom });
                Label(box, label, length);
                done += i % 2 == 0 && Read<std::uint16_t>(box + 0x118) > TextRoom - 1;
            }
            Logging.Log("[botw-coop] minigames in het menu : %d van %d knoppen met ruimte voor lange namen", done, MaxRows);
        }

        /* De regels van het spel lenen : tekst en grijs onthouden. */
        bool Borrow() {
            s_RowCount = 0;
            s_MiniRow = -1;
            const char* why[MaxRows] = {};
            for (int i = 0; i < MaxRows; i++) {
                const auto button = Call<std::uintptr_t>(FindButton, s_Page, RowIds[i]);
                why[i] = WhyHidden(button);
                if (why[i] != nullptr)
                    continue;
                Row& row = s_Rows[s_RowCount];
                row = Row {};
                row.m_Button = button;
                row.m_Text = TextOf(button);
                const auto text = row.m_Text != 0 ? Read<std::uintptr_t>(row.m_Text + 0xe0) : 0;
                const int length = row.m_Text != 0 ? Read<std::uint16_t>(row.m_Text + 0x11a) : 0;
                if (text == 0 || length >= static_cast<int>(sizeof(row.m_Label) / sizeof(row.m_Label[0]))) {
                    why[i] = row.m_Text == 0 ? "geen tekstvak" : text == 0 ? "geen tekst" : "tekst te lang";
                    continue;
                }
                std::memcpy(row.m_Label, reinterpret_cast<const void*>(text), length * sizeof(char16_t));
                row.m_Length = length;
                row.m_Grey = Call<bool>(IsGreyed, button);
                const auto dim = TextOf(button, "T_Btn_01");
                const auto dimText = dim != 0 ? Read<std::uintptr_t>(dim + 0xe0) : 0;
                const int dimLength = dim != 0 ? Read<std::uint16_t>(dim + 0x11a) : 0;
                if (dimText != 0 && dimLength < static_cast<int>(sizeof(row.m_DimLabel) / sizeof(row.m_DimLabel[0]))) {
                    std::memcpy(row.m_DimLabel, reinterpret_cast<const void*>(dimText), dimLength * sizeof(char16_t));
                    row.m_Dim = dim;
                    row.m_DimLength = dimLength;
                    row.m_DimAlpha = Read<std::uint8_t>(dim + 0x59);
                }
                row.m_Font[0] = Read<float>(row.m_Text + 0x100);
                row.m_Font[1] = Read<float>(row.m_Text + 0x104);
                if (button == s_Mini)
                    s_MiniRow = s_RowCount;
                s_RowCount++;
            }
            if (s_RowCount >= 4 && s_MiniRow >= 0) {
                for (int i = 0; i < s_RowCount; i++)
                    if (s_Rows[i].m_Dim != 0)
                        Write<std::uint8_t>(s_Rows[i].m_Dim + 0x59, 110);   /* grijs, maar te lezen */
                return true;
            }
            Logging.Log("[botw-coop] minigames in het menu : maar %d knoppen herkend, lijst niet geopend", s_RowCount);
            for (int i = 0; i < MaxRows; i++)
                Logging.Log("[botw-coop] minigames in het menu : knop 0x%x : %s", RowIds[i], why[i] != nullptr ? why[i] : "goed");
            s_RowCount = 0;
            return false;
        }

        void GiveBack() {
            SetTitle(-1, 0);
            for (int i = 0; i < s_RowCount; i++) {
                Row& row = s_Rows[i];
                Call<void>(SetFontSize, row.m_Text, static_cast<const void*>(row.m_Font));
                Label(row.m_Text, row.m_Label, row.m_Length);
                if (row.m_Dim != 0) {
                    Call<void>(SetFontSize, row.m_Dim, static_cast<const void*>(row.m_Font));
                    Label(row.m_Dim, row.m_DimLabel, row.m_DimLength);
                    Write<std::uint8_t>(row.m_Dim + 0x59, row.m_DimAlpha);
                }
                Show(row, true);
                Grey(row.m_Button, row.m_Grey);
            }
            s_RowCount = 0;
            s_View = View::Closed;
            s_Sure = s_Waiting = false;
            s_RefusedMs = 0;
            s_ListMs.store(0, std::memory_order_relaxed);
            HideTips(false);
        }

        const char* NameOf(const coop::minigame::Info& info) { return Tr(info.m_NameNl, info.m_NameEn); }

        const char* Explain(const char* id) {
            const auto starts = [&](const char* with) { return std::strncmp(id, with, std::strlen(with)) == 0; };
            if (starts("surf"))
                return Tr("Glijd op je schild door de poorten", "Surf your shield through the gates");
            if (starts("gli") || starts("zwe"))
                return Tr("Zweef door de poorten naar de finish", "Glide through the gates to the finish");
            if (starts("cli") || starts("kli"))
                return Tr("Wie is het eerst boven?", "Who reaches the top first?");
            if (starts("bow") || starts("arch") || starts("boog"))
                return Tr("Raak zoveel mogelijk doelen", "Hit as many targets as you can");
            return "";
        }

        int PlayersNow() { return 1 + coop::players::g_Table.Count(); }

        /* Een regel van de uitslag : "1. Naam 1:02,3". */
        void ResultText(const coop::minigame::Result& r, int nameChars, char* out, std::size_t cap) {
            char value[24] = {};
            if (r.m_Gone)
                std::snprintf(value, sizeof(value), "%s", Tr("gestopt", "stopped"));
            else if (r.m_Points)
                std::snprintf(value, sizeof(value), r.m_Gate == 1 ? Tr("%d punt", "%d point") : Tr("%d punten", "%d points"), r.m_Gate);
            else if (r.m_Done && r.m_TimeMs != 0)
                rules::Time(r.m_TimeMs, coop::config::g_English, value, sizeof(value));
            else if (r.m_Gates > 0)
                std::snprintf(value, sizeof(value), "%d/%d", r.m_Gate, r.m_Gates);
            else
                std::snprintf(value, sizeof(value), "...");
            char place[12] = "-";
            if (r.m_Place > 0)
                std::snprintf(place, sizeof(place), "%d.", r.m_Place);
            const auto name = coop::net_probe::ShortName(r.m_Id, nameChars);
            std::snprintf(out, cap, "%s %s %s", place, r.m_Id == 0 ? Tr("Jij", "You") : name.c, value);
        }

        bool Running(coop::minigame::State state) {
            return state == coop::minigame::State::Countdown || state == coop::minigame::State::Playing;
        }

        /* De minigames in de lijst, in de volgorde van minigame.cpp. */
        int Listed(int wanted) {
            int n = 0;
            for (int game = 0; game < coop::minigame::Count(); game++)
                if (coop::minigame::Offered(game) && n++ == wanted)
                    return game;
            return wanted < 0 ? n : rules::Empty;   /* onder nul : hoeveel het er zijn */
        }

        /* Minigame op deze regel van de lijst, of Empty, More of Leave. */
        int GameOn(int row) {
            const int at = rules::GameAt(s_RowCount, Listed(-1), s_ListPage, row, s_MiniRow);
            return at >= 0 ? Listed(at) : at;
        }

        int AloneRow() { return rules::AloneRow(s_GameRow, rules::LeaveRow(s_RowCount, Listed(-1), s_MiniRow)); }
        /* Buiten de lijst staat Terug op onze eigen knop, waar de cursor bij het openen op staat : nooit zomaar op Stoppen. */
        int LeaveRow() { return s_View == View::Detail ? AloneRow() + 2 : s_MiniRow; }

        bool Finishing() { return coop::minigame::Racing() > 0; }

        /* Regel vullen ; lege tekst : weg. */
        void Fill(Row& row, const char* text, bool grey) {
            Show(row, text[0] != '\0');
            if (text[0] == '\0')
                return;
            Label(row, text);
            Grey(row.m_Button, grey);
        }

        /* Elke weergave houdt de regel waar net op gedrukt is : zo staat de cursor nooit op een verborgen knop. */
        void Draw() {
            SetTitle(-1, 0);
            const int title = s_View == View::Detail ? rules::TitleRow(s_RowCount, AloneRow()) : -1;
            const auto state = coop::minigame::Now();
            const bool finished = state == coop::minigame::State::Finished;
            coop::minigame::Result results[coop::minigame::MaxResults];
            const int found = s_View == View::Result ? coop::minigame::Results(results) : 0;
            for (int i = 0; i < s_RowCount; i++) {
                char text[64] = {};
                const auto say = [&](const char* what) { std::snprintf(text, sizeof(text), "%s", what); };
                bool grey = false;
                const int line = i > s_MiniRow ? i - 1 : i;   /* zonder onze eigen knop */
                if (s_View == View::List) {
                    const int game = GameOn(i);
                    if (game == rules::Leave)
                        say(Tr("Terug", "Back"));
                    else if (game == rules::More)
                        say(Tr("Meer...", "More..."));
                    else if (game >= 0) {
                        say(NameOf(coop::minigame::Get(game)));
                        grey = PlayersNow() < coop::minigame::Get(game).m_MinPlayers;
                    }
                } else if (i == LeaveRow()) {
                    say(Tr("Terug", "Back"));
                } else if (s_View == View::Detail) {
                    if (i == AloneRow()) {
                        say(Tr("Alleen spelen", "Play alone"));
                        grey = coop::minigame::Get(s_Game).m_MinPlayers > 1;
                    } else if (i == AloneRow() + 1) {
                        say(Tr("Samen met anderen", "Play with others"));
                        grey = PlayersNow() < 2;
                    } else if (i == title)
                        say(NameOf(coop::minigame::Get(s_Game)));
                } else if (s_View == View::Result) {
                    if (line < found)
                        ResultText(results[line], 8, text, sizeof(text));
                    else if (line == 0)
                        say(Tr("Nog geen uitslag", "No results yet"));
                } else if (line == 0) {
                    say(finished ? Tr("Uitslag", "Results") : Tr("Naar checkpoint", "To checkpoint"));
                    grey = !finished && !Running(state);
                } else if (line == 1) {
                    say(finished ? Tr("Nog eens", "Play again") : Tr("Opnieuw", "Restart"));
                    grey = finished ? Finishing() : !Running(state) || coop::minigame::Together();   /* de anderen rijden nog */
                } else if (line == 2)
                    say(s_Sure ? Tr("Zeker stoppen?", "Really stop?") : Tr("Stoppen", "Stop"));
                Fill(s_Rows[i], text, grey);
            }
            if (title >= 0)
                SetTitle(title, AloneRow());
        }

        void Go(View view) {
            s_View = view;
            s_Sure = false;
            s_RefusedMs = 0;
            s_PressSeen = s_Presses.load(std::memory_order_relaxed);
            s_DetailMs = coop::clock::NowMs();
            Draw();
        }

        void Ask(Wish wish, int game = 0) {
            s_Reply.store(Reply::None, std::memory_order_relaxed);
            s_Wish.store(static_cast<int>(wish) * 1000 + game, std::memory_order_release);
            s_Waiting = true;
            s_WaitMs = coop::clock::NowMs();
        }

        void Back() {
            Sound("mc_Cancel");
            if (s_View == View::Detail)
                Go(View::List);
            else if (s_View == View::Result)
                Go(View::Play);
            else
                GiveBack();
        }

        const char* BlockText(rules::Block block) {
            switch (block) {
                case rules::Block::HostAway: return Tr("Kan nu niet: de host is weg", "Not now: the host is away");
                case rules::Block::Dungeon: return Tr("Kan nu niet: ga eerst naar buiten", "Not now: go outside first");
                case rules::Block::Event: return Tr("Kan nu niet: er loopt een gesprek of filmpje", "Not now: a talk or cutscene is running");
                case rules::Block::Fight: return Tr("Kan nu niet: er is een vijand dichtbij", "Not now: an enemy is close");
                default: return "";
            }
        }

        /* Wie al speelt, kan altijd bij Stoppen. */
        bool Blocked() { return !coop::minigame::Active() && s_Block.load(std::memory_order_relaxed) != rules::Block::None; }

        /* A op een knop terwijl onze lijst openstaat : er gaat niets naar het spel, dus nooit opslaan of laden. */
        void Choose(std::uintptr_t button) {
            if (s_Waiting)
                return;
            int row = -1;
            for (int i = 0; i < s_RowCount; i++)
                if (s_Rows[i].m_Button == button)
                    row = i;
            if (row < 0 || row == s_TitleRow || s_Rows[row].m_Hidden || Call<bool>(IsGreyed, button))
                return;
            /* Alleen of samen : dat moet een nieuwe druk zijn, en niet de tweede tik van een dubbele. */
            if (s_View == View::Detail && (s_Presses.load(std::memory_order_relaxed) == s_PressSeen || coop::clock::NowMs() - s_DetailMs < 500))
                return;
            if (s_View == View::List ? GameOn(row) == rules::Leave : row == LeaveRow())
                return Back();
            Sound("mc_Decide");
            const int line = row > s_MiniRow ? row - 1 : row;
            const bool finished = coop::minigame::Now() == coop::minigame::State::Finished;
            if (s_View == View::List) {
                const int game = GameOn(row);
                if (game == rules::More) {
                    s_ListPage = (s_ListPage + 1) % rules::Pages(s_RowCount, Listed(-1));
                    Draw();
                } else if (game >= 0) {
                    s_Game = game;
                    s_GameRow = row;
                    Go(View::Detail);
                }
            } else if (s_View == View::Detail) {
                Ask(row == AloneRow() ? Wish::Start : Wish::StartTogether, s_Game);
            } else if (s_View == View::Play && line == 0) {
                if (finished)
                    Go(View::Result);
                else
                    Ask(Wish::Checkpoint);
            } else if (s_View == View::Play && line == 1) {
                Ask(Wish::Restart);
            } else if (s_View == View::Play && s_Sure) {
                Ask(Wish::Leave);
            } else if (s_View == View::Play) {
                s_Sure = true;
                Draw();
            }
        }

        /* Uitleg onderaan (HelpText), hoogstens 64 tekens. */
        void UpdateHelp(std::uint64_t now) {
            const auto say = [](const char* what) { std::snprintf(s_Help, sizeof(s_Help), "%s", what); };
            s_Help[0] = '\0';
            if (s_View == View::Closed) {
                const auto save = coop::saves::ReadOnly() ? Call<std::uintptr_t>(FindButton, s_Page, SaveId) : 0;
                if (Plausible(save) && Pointed(save))
                    say(coop::minigame::Active() ? Tr("Opslaan kan weer na de minigame", "You can save again after the minigame")
                                                 : Tr("Je save is veilig: laad hem of sluit het spel", "Your save is safe: load it or close the game"));
                else if (Pointed(s_Mini))
                    say(Blocked() ? BlockText(s_Block.load(std::memory_order_relaxed))
                        : coop::minigame::Active() ? Tr("Checkpoint, opnieuw of stoppen", "Checkpoint, restart or stop")
                                                   : Tr("Kleine spelletjes, alleen of samen", "Small games, alone or together"));
                return;
            }
            if (s_Waiting)
                return say(Tr("Even wachten...", "One moment..."));
            if (s_RefusedMs != 0 && now - s_RefusedMs < 6000) {
                const char* why = s_Refusal.load(std::memory_order_relaxed);
                return say(why[0] != '\0' ? why : Tr("Kan nu niet", "Not possible now"));
            }
            if (s_View == View::Detail && AloneRow() + 1 < s_RowCount && Pointed(s_Rows[AloneRow() + 1].m_Button))
                return say(PlayersNow() < 2 ? Tr("Er speelt nu niemand mee", "Nobody else is playing now")
                                            : Tr("Iedereen krijgt een vraag, daarna tegelijk starten", "Everyone is asked, then you all start together"));
            if (s_View == View::Detail && !Pointed(s_Rows[AloneRow()].m_Button))
                return say(Tr("Terug naar de lijst", "Back to the list"));
            if (s_View == View::Detail) {
                const std::uint32_t best = coop::minigame::BestMs(s_Game);
                char time[12] = {};
                if (best != 0)
                    rules::Time(best, coop::config::g_English, time, sizeof(time));
                if (const int points = coop::minigame::BestPoints(s_Game); points > 0) {
                    std::snprintf(s_Help, sizeof(s_Help), Tr("Je eigen punten (beste: %d), de anderen spelen gewoon door", "Your own score (best: %d), the others just play on"), points);
                    return;
                }
                if (best == 0)
                    return say(Tr("Je eigen tijd, de anderen spelen gewoon door", "Your own time, the others just play on"));
                std::snprintf(s_Help, sizeof(s_Help), Tr("Je eigen tijd (beste: %s), de anderen spelen gewoon door", "Your own time (best: %s), the others just play on"), time);
                return;
            }
            for (int i = 0; s_View == View::List && i < s_RowCount; i++) {
                const int game = Pointed(s_Rows[i].m_Button) ? GameOn(i) : rules::Empty;
                if (game < 0)
                    continue;
                const auto& info = coop::minigame::Get(game);
                const char* text = Explain(info.m_Id);
                std::snprintf(s_Help, sizeof(s_Help), "%s%s%d-%d %s", text, text[0] != '\0' ? " \xc2\xb7 " : "", info.m_MinPlayers, info.m_MaxPlayers,
                    Tr("spelers", "players"));
                return;
            }
            coop::key_icons::Fill(s_View == View::List ? Tr("{A}: kiezen \xc2\xb7 {B}: terug", "{A}: choose \xc2\xb7 {B}: back") : Tr("{B}: terug", "{B}: back"),
                s_Help, sizeof(s_Help));
        }

#ifdef COOP_REMOTE_PAD
        /* Voor tools/menuproef.sh : op welke knop staat de cursor ? Alleen als het verandert. */
        void LogCursor(bool opened) {
            static std::uint32_t s_Last = 0;
            if (opened)
                s_Last = 0;
            std::uint32_t at = 0;
            for (std::uint32_t id = FirstId; id <= MiniId; id++) {
                const auto button = Call<std::uintptr_t>(FindButton, s_Page, id);
                if (Plausible(button) && Pointed(button))
                    at = id;
            }
            if (at != 0 && at != s_Last)
                Logging.Log("[botw-coop] minigames in het menu (test) : cursor op 0x%x, weergave %d", at, static_cast<int>(s_View));
            s_Last = at;
        }
#endif

        void UpdatePage(std::uint64_t now) {
#ifdef COOP_REMOTE_PAD
            LogCursor(now - s_CalcMs > 1000);
#endif
            /* Het menu was dicht (bijvoorbeeld door het spel zelf) : opnieuw beginnen met de gewone regels. */
            if (s_View != View::Closed && now - s_CalcMs > 1000)
                GiveBack();
            s_CalcMs = now;
            s_PageMs.store(now, std::memory_order_relaxed);
            Move(s_MiniPane, MiniY);
            const float up = s_View == View::List || s_View == View::Detail ? ListUp : 0.0f;
            Move(s_GroupPane, GroupY + up);
            Move(s_DlcPane, DlcY + up);
            /* Het merkteken "nieuw" van de zevende knop hoort niet bij ons. */
            if (const auto mark = Read<std::uintptr_t>(s_Page + 0x1c0); Plausible(mark))
                Virtual<void>(mark, 0xd0);
            const bool back = s_Back.exchange(false, std::memory_order_acquire);
            if (s_View == View::Closed) {
                Grey(s_Mini, false);   /* nooit grijs : wie erop drukt ziet de spellen, en bij het starten waarom het nu niet kan */
                return UpdateHelp(now);
            }
            s_ListMs.store(now, std::memory_order_relaxed);
            if (s_Waiting) {
                const Reply reply = s_Reply.exchange(Reply::None, std::memory_order_acquire);
                if (reply == Reply::Yes) {
                    GiveBack();
                    s_CloseMs.store(now + 80, std::memory_order_relaxed);   /* menu dicht : het spel moet weer lopen */
                    return UpdateHelp(now);
                }
                /* Geen antwoord van de speldraad : de wens gaat van tafel, behalve als hij net wordt uitgevoerd. */
                const bool late = reply == Reply::None && now - s_WaitMs > 3000 && s_Wish.exchange(0, std::memory_order_relaxed) != 0;
                if (late)
                    s_Refusal.store("", std::memory_order_relaxed);
                if (late || reply == Reply::No) {
                    s_Waiting = false;
                    s_RefusedMs = now;
                    Sound("mc_prohibited");
                }
            } else if (back) {
                Back();
            } else if ((s_View == View::Play || s_View == View::Result) && !coop::minigame::Active()) {
                GiveBack();   /* de minigame is ondertussen gestopt */
            }
            for (int i = 0; i < s_RowCount; i++)
                if (s_Rows[i].m_Hidden)
                    Show(s_Rows[i], false);
            HideTips(s_View != View::Closed);
            if (s_TitleRow >= 0)
                PlaceTitle(AloneRow());
            UpdateHelp(now);
        }

        /* ---- Knop maken (recept van main+0xdcece0) ---- */

        bool AddButton(std::uintptr_t self, std::uintptr_t heap) {
            const auto root = LayoutRoot(self);
            const auto source = Call<std::uintptr_t>(FindButton, self, std::uint32_t { 0x50 });
            const auto group = FindPane(root, "N_DLCbtn_02"), all = FindPane(root, "N_BtnAll_00");
            const auto screen = Read<std::uintptr_t>(self + 0x128);
            if (Call<std::uintptr_t>(FindButton, self, MiniId) != 0)
                return false;
            if (!Plausible(source) || LayoutRoot(source) == 0 || group == 0 || all == 0 || !Plausible(screen))
                return false;
            const auto layout = Call<std::uintptr_t>(Allocate, std::size_t { 0x98 }, heap, 8);
            if (layout == 0)
                return false;
            Call<void>(CopyLayout, layout, Read<std::uintptr_t>(source + 0x20), "Pa_CoopMini_00", std::uintptr_t { 0 });
            const auto part = Read<std::uintptr_t>(layout + 0x18);
            const auto mark = Call<std::uintptr_t>(FindAnimation, layout, "New", 0);
            const auto text = Plausible(part) ? FindPane(part, "T_Btn_00") : 0;
            const auto pane = mark != 0 && text != 0 && Read<std::uintptr_t>(text) == Base() + TextBoxVtable
                ? Call<std::uintptr_t>(Allocate, std::size_t { 0xe0 }, heap, 8) : 0;
            const auto button = pane != 0 ? Call<std::uintptr_t>(Allocate, std::size_t { 0x68 }, heap, 8) : 0;
            if (button == 0)
                return false;
            Call<void>(CopyPane, pane, group);
            Call<void>(NamePane, pane, "N_CoopMini_00");
            Call<void>(AppendPane, all, pane);
            Write<float>(pane + 0x30, 0.0f);
            Write<float>(pane + 0x34, MiniY);
            Write<float>(pane + 0x38, 0.0f);
            Write<std::uint8_t>(pane + 0x58, Read<std::uint8_t>(pane + 0x58) | 0x11);   /* zichtbaar, opnieuw uitrekenen */
            Call<void>(AppendPane, pane, part);
            /* Zoals het spel : alleen als bron als het echt een SelectButton is. */
            const auto wanted = Call<std::uintptr_t>(SelectButtonType);
            auto type = Virtual<std::uintptr_t>(source, 0x8);
            while (type != 0 && type != wanted)
                type = Read<std::uintptr_t>(type);
            Call<void>(MakeButton, button, type != 0 ? source : std::uintptr_t { 0 }, layout, heap);
            Write<std::uint32_t>(button + 0x44, MiniId);
            Write<std::uintptr_t>(self + 0x160, button);
            Write<std::uintptr_t>(self + 0x1c0, mark);
            Call<void>(AddToScreen, screen, button);
            s_Mini = button;
            s_MiniPane = pane;
            s_GroupPane = FindPane(root, "N_DLCbtn_01");
            s_DlcPane = FindPane(root, "N_DLCbtn_00");
            s_TipsPane = FindPane(root, "Pa_AllTips_00");
            Label(text, "Minigames");
            /* Het tekstvak voor grijs heeft anders nog de tekst van de knop waarvan deze een kopie is ("Ability Controls", gezien op 28-12-2026). */
            if (const auto dim = FindPane(part, "T_Btn_01"); dim != 0 && Read<std::uintptr_t>(dim) == Base() + TextBoxVtable)
                Label(dim, "Minigames");
            return true;
        }

        void Setup(std::uintptr_t self, std::uintptr_t heap) {
            s_Page = s_Mini = s_TipsPane = 0;   /* nieuw menu : de oude knoppen bestaan niet meer */
            s_RowCount = 0;
            s_View = View::Closed;
            s_Sure = s_Waiting = false;
            s_TipsHidden = false;
            s_TitleRow = -1;
            s_CalcMs = 0;
            s_ListMs.store(0, std::memory_order_relaxed);
            Call<void>(PageSetup, self, heap);
            key_tips::SystemMade(self);
            if (coop::minigame::Count() == 0)
                return;
            const bool made = Read<std::uintptr_t>(self + 0x160) == 0 && AddButton(self, heap);
            if (made) {
                s_Page = self;
                GrowTexts();
            }
            Logging.Log("[botw-coop] minigames in het menu : knop %s", made ? "gemaakt" : "NIET gemaakt, het systeemmenu ziet er anders uit dan verwacht");
        }

        void Calc(std::uintptr_t self) {
            Call<void>(PageCalc, self);
            key_tips::SystemFrame(self);
            if (s_Page != 0 && self == s_Page)
                return UpdatePage(coop::clock::NowMs());
            static bool s_Said = false;
            if (s_Page == 0 && !s_Said && coop::minigame::Count() != 0) {
                s_Said = true;
                Logging.Log("[botw-coop] minigames in het menu : systeemmenu zonder onze knop (was het al opgezet voor wij begonnen ?)");
            }
        }

        void Decide(std::uintptr_t self, std::uintptr_t button) {
            /* Tijdens een minigame mag het spel niet opslaan (saves.cpp), maar zijn venster Opslaan vraagt dat niet : het bleef voor altijd op
               "Saving" staan (gezien op 29-12-2026). Dus gaat dat venster dan niet open ; de uitleg staat onderaan (UpdateHelp). */
            if ((s_Page != self || s_View == View::Closed) && Plausible(button) && Read<std::uint32_t>(button + 0x44) == SaveId && coop::saves::ReadOnly()) {
                if (const auto screen = Read<std::uintptr_t>(self + 0x128); Plausible(screen))
                    Virtual<void>(screen, 0x210, "mc_prohibited");
                Logging.Log("[botw-coop] minigames in het menu : opslaan geweigerd, dat mag nu niet");
                return;
            }
            if (s_Page == 0 || self != s_Page || (s_View == View::Closed && button != s_Mini))
                return Call<void>(PageDecide, self, button);
            if (s_View != View::Closed)
                return Choose(button);
            if (!Borrow())
                return;
            Sound("mc_Decide");
            s_ListPage = 0;
            s_ListMs.store(coop::clock::NowMs(), std::memory_order_relaxed);
            s_Back.store(false, std::memory_order_relaxed);
            Go(coop::minigame::Active() ? View::Play : View::List);
            Logging.Log("[botw-coop] minigames in het menu : lijst open (%d regels, %d minigames, toestand %d)", s_RowCount, Listed(-1),
                static_cast<int>(coop::minigame::Now()));
        }

        /* Ook zonder minigames : het overzicht van de knoppen staat op dezelfde bladzijde (key_tips). Alleen als alle drie de vakken nog van het
           spel zijn. */
        void Install() {
            const auto table = Base() + PageVtable;
            const struct {
                std::uintptr_t m_Slot, m_Old, m_New;
            } slots[] = {
                { table + SlotSetup, Base() + PageSetup, reinterpret_cast<std::uintptr_t>(&Setup) },
                { table + SlotCalc, Base() + PageCalc, reinterpret_cast<std::uintptr_t>(&Calc) },
                { table + SlotDecide, Base() + PageDecide, reinterpret_cast<std::uintptr_t>(&Decide) },
            };
            for (const auto& slot : slots) {
                MemoryInfo info {};
                u32 page = 0;
                if (R_FAILED(svcQueryMemory(&info, &page, slot.m_Slot)) || (info.perm & Perm_Rw) != Perm_Rw || Read<std::uintptr_t>(slot.m_Slot) != slot.m_Old) {
                    Logging.Log("[botw-coop] minigames in het menu : vtable main+0x%lx niet zoals verwacht (rechten %u) : geen knop",
                        PageVtable, static_cast<unsigned>(info.perm));
                    return;
                }
            }
            for (const auto& slot : slots)
                __atomic_store_n(reinterpret_cast<std::uintptr_t*>(slot.m_Slot), slot.m_New, __ATOMIC_RELEASE);
            Logging.Log("[botw-coop] minigames in het menu : drie vakken van vtable main+0x%lx overgenomen (0 haken)", PageVtable);
        }

        /* ---- De vraag van een ander (tpa.cpp stelt hem) ---- */

        char s_Question[96] = {}, s_QuestionGame[32] = {};

        void FollowInvite() {
            static bool s_Open = false;
            static coop::minigame::Invite s_Last;
            coop::minigame::Invite invite;
            const bool open = coop::minigame::Invited(invite);
            if (open == s_Open && (!open || (invite.m_Index == s_Last.m_Index && invite.m_From == s_Last.m_From)))
                return;
            if (s_Open)
                coop::tpa::AskGame(false);
            s_Open = open;
            s_Last = invite;
            if (!open)
                return;
            const char* game = NameOf(coop::minigame::Get(invite.m_Index));
            std::snprintf(s_QuestionGame, sizeof(s_QuestionGame), "%s", game);
            std::snprintf(s_Question, sizeof(s_Question), Tr("%s: doe je mee met %s?", "%s: will you join %s?"),
                coop::net_probe::ShortName(invite.m_From, 13).c, game);
            if (coop::TextLength(s_Question) > coop::notify::BannerChars)
                std::snprintf(s_Question, sizeof(s_Question), Tr("%s vraagt: %s?", "%s asks: %s?"), coop::net_probe::ShortName(invite.m_From, 13).c, game);
            coop::tpa::AskGame(true);
        }

        /* ---- Uitslag ---- */

        std::atomic<std::uint64_t> s_HudMs { 0 };

        /* Zonder HUD (Pro) staat de uitslag niet in beeld : dan de winnaar en jijzelf als bericht. */
        void AnnounceResult(std::uint64_t now) {
            static std::uint64_t s_Since = 0;
            static bool s_Told = false;
            if (!coop::minigame::ResultOn()) {
                s_Since = 0;
                s_Told = false;
                return;
            }
            if (s_Since == 0 || Finishing())
                s_Since = now;
            if (s_Told || now - s_Since < 2000)
                return;
            s_Told = true;
            if (now - s_HudMs.load(std::memory_order_relaxed) < 1500)
                return;
            coop::minigame::Result results[coop::minigame::MaxResults];
            const int count = coop::minigame::Results(results);
            for (int i = 0; i < count; i++)
                if (i == 0 || results[i].m_Id == 0) {
                    char text[96];
                    ResultText(results[i], 20, text, sizeof(text));
                    coop::notify::Post(text, coop::notify::TagMinigame);
                }
        }

    }

    void OnFrame() {
        if (!coop::game::IsSupported())
            return;
        static bool s_Installed = false;
        if (!s_Installed) {
            s_Installed = true;
            Install();
        }
        if (coop::minigame::Count() == 0)
            return;
        const auto now = coop::clock::NowMs();
        FollowInvite();
        AnnounceResult(now);
        /* Alleen met het systeemmenu open : kan er nu een minigame beginnen ? */
        static std::uint64_t s_CheckedMs = 0;
        if (now - s_PageMs.load(std::memory_order_relaxed) < 500 && now - s_CheckedMs >= 500) {
            s_CheckedMs = now;
            char stage[64] = {};
            const bool field = coop::game::IsWorldReady() && coop::game::ReadStageKey(stage) && std::strcmp(stage, "MainField") == 0;
            s_Block.store(rules::WhyBlocked(coop::host_wait::Waiting(), field, coop::cutscene::IsEventActive(), field && coop::cutscene::EnemyNear()),
                std::memory_order_relaxed);
        }
        const int wish = s_Wish.exchange(0, std::memory_order_acquire);
        if (wish == 0)
            return;
        bool done = true;
        switch (static_cast<Wish>(wish / 1000)) {
            case Wish::Start:
            case Wish::StartTogether:
                if (Blocked()) {
                    done = false;
                    s_Refusal.store(BlockText(s_Block.load(std::memory_order_relaxed)), std::memory_order_relaxed);
                    break;
                }
                done = coop::minigame::Start(wish % 1000, static_cast<Wish>(wish / 1000) == Wish::StartTogether);
                s_Refusal.store(done ? "" : coop::minigame::Reason(), std::memory_order_relaxed);
                break;
            case Wish::Restart: coop::minigame::Restart(); break;
            case Wish::Checkpoint: coop::minigame::ToCheckpoint(); break;
            case Wish::Leave: coop::minigame::Leave(); break;
            default: break;
        }
        Logging.Log("[botw-coop] minigames in het menu : wens %d, minigame %d : %s", wish / 1000, wish % 1000, done ? "doorgegeven" : "geweigerd");
        s_Reply.store(done ? Reply::Yes : Reply::No, std::memory_order_release);
    }

    std::uint64_t FilterPad(std::uint64_t buttons) {
        constexpr std::uint64_t ButtonA = 1ull << 0, ButtonB = 1ull << 1, StickClicks = 3ull << 4, DPad = 0xfull << 12;
        static std::uint64_t s_Before = 0, s_Taken = 0;
        const auto last = s_ListMs.load(std::memory_order_relaxed);
        const auto pressed = buttons & ~s_Before;
        s_Before = buttons;
        if ((pressed & ButtonA) != 0)
            s_Presses.fetch_add(1, std::memory_order_relaxed);
        if (last != 0 && coop::clock::NowMs() < last + 500) {
            if ((pressed & ButtonB) != 0)
                s_Back.store(true, std::memory_order_release);
            s_Taken |= buttons & ~(ButtonA | StickClicks | DPad | coop::StickLMask);
        }
        /* Wat bij het sluiten nog vaststaat, krijgt het spel pas bij een volgende druk. */
        s_Taken &= buttons;
        return buttons & ~s_Taken;
    }

    std::uint64_t Press() {
        /* Een druk kwam niet altijd aan (29-12-2026 : drie van de drie keer bleef het menu open, en dan mag het spel niet opslaan). Dus nog
           eens, zolang de bladzijde Systeem echt nog loopt. */
        auto from = s_CloseMs.load(std::memory_order_relaxed);
        const auto page = s_PageMs.load(std::memory_order_relaxed), now = coop::clock::NowMs();
        if (from == 0)
            return 0;
        if (rules::CloseDone(now, from, page)) {   /* dicht : wie het menu daarna zelf opent, houdt het open */
            s_CloseMs.compare_exchange_strong(from, 0, std::memory_order_relaxed);
            return 0;
        }
        if (!rules::ClosePress(now, from, page))
            return 0;
        static std::atomic<std::uint64_t> s_Said { 0 };
        const auto turn = from + (now - from) / rules::ClosePeriodMs;
        if (s_Said.exchange(turn, std::memory_order_relaxed) != turn)
            Logging.Log("[botw-coop] minigames in het menu : menu dicht, druk %d", static_cast<int>((now - from) / rules::ClosePeriodMs) + 1);
        return 1ull << 1;
    }

    bool HelpText(char* out, std::size_t cap) {
        if (s_Page == 0 || s_Help[0] == '\0' || coop::clock::NowMs() - s_CalcMs > 200)
            return false;
        std::snprintf(out, cap, "%s", s_Help);
        return true;
    }

    /* Na de uitslag stelt onze eigen minigame de vraag : dan speelt er al een, en kan er van een ander geen openstaan. */
    static bool Again() { return coop::minigame::Now() == coop::minigame::State::Finished; }
    const char* Question() {
        static char s_Keys[96];   /* speldraad (tpa.cpp) */
        return !Again() ? s_Question : coop::mouse_input::KeyText(s_Keys, sizeof(s_Keys), coop::notify::BannerChars, coop::mouse::Ask::Again) ? s_Keys
            : Tr("Houd in: links = nog eens, rechts = terug", "Hold a stick in: left = again, right = back");
    }
    const char* QuestionGame() { return Again() ? Tr("Nog eens", "Again") : s_QuestionGame; }

    /* Tijdens een spel om punten staat er bovenaan een regel met de stand. */
    static bool ScoreOn() { return coop::minigame::Now() == coop::minigame::State::Playing && coop::minigame::ByPoints(coop::minigame::Current()); }
    /* Tijdens een race bovenaan een regel met de volgende poort. Met een open menu en na een paar seconden is alles weg. */
    static bool GuideOn() { return coop::minigame::Now() == coop::minigame::State::Playing && !ScoreOn(); }
    bool HudOn() { return coop::minigame::ResultOn() || ((ScoreOn() || GuideOn()) && (coop::game::PauseReasons() & coop::game::PauseMenu) == 0); }

    void HudLine(int n, char16_t (&out)[HudChars + 1]) {
        s_HudMs.store(coop::clock::NowMs(), std::memory_order_relaxed);
        coop::minigame::Result results[coop::minigame::MaxResults];
        const int count = coop::minigame::Results(results), current = coop::minigame::Current();
        char text[96] = {};
        if (ScoreOn()) {
            for (int i = 0, used = 0; n == 0 && i < count && used < static_cast<int>(sizeof(text)); i++) {
                const auto& r = results[i];
                if (!r.m_Gone)
                    used += std::snprintf(text + used, sizeof(text) - static_cast<std::size_t>(used), "%s%s %d", used > 0 ? "   " : "",
                        r.m_Id == 0 ? Tr("Jij", "You") : coop::net_probe::ShortName(r.m_Id, count > 3 ? 4 : 7).c, r.m_Gate);
            }
        } else if (GuideOn()) {
            if (n == 0)
                coop::minigame_track::Guide(text, sizeof(text));
        } else if (n == 0)
            std::snprintf(text, sizeof(text), "%s %s", coop::minigame::Racing() > 0 ? Tr("Tussenstand", "So far") : Tr("Uitslag", "Results"), current >= 0 ? NameOf(coop::minigame::Get(current)) : "");
        else if (n > coop::minigame::MaxResults)
            coop::minigame::Record(text, sizeof(text));
        else if (n <= count)
            ResultText(results[n - 1], 16, text, sizeof(text));
        rules::ToUtf16(text, out, HudChars + 1);
    }

}
