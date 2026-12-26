#include "mail.hpp"

#include "flags.hpp"
#include "item_share.hpp"
#include "mail_table.hpp"
#include "minigame_guard.hpp"
#include "saves.hpp"
#include "transfers.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace coop::mail {

    namespace {
        struct Line {
            char m_Text[LineSize + 24];
        };
        /* De relay stuurt er tot 64 tegelijk (MAIL_WINDOW), en na opnieuw verbinden nog eens, ook als het spel net laadt. */
        coop::flags::Queue<Line, 160> s_In;            /* netwerkdraad -> speldraad */
        coop::flags::Queue<std::uint64_t, 256> s_Acks; /* speldraad -> netwerkdraad */
        std::atomic<bool> s_Dropped { false };         /* iets paste niet : pas na opnieuw verbinden komt het terug */

        Table<96> s_Table;                             /* meer dan de relay per speler bewaart (MAX_MAILS) */

        void Ack(std::uint64_t id) {
            if (!s_Acks.Push(id))
                Logging.Log("[botw-coop] post : bevestiging %016" PRIx64 " past niet in de wachtrij, later opnieuw", id);
        }

        Result Dispatch(std::uint64_t id, const char* line) {
            if (std::strncmp(line, "GIV", 3) == 0)
                return coop::transfers::OnMail(id, line);
            if (std::strncmp(line, "ARMR ", 5) == 0 || std::strncmp(line, "KITM ", 5) == 0)
                return coop::item_share::OnMail(id, line);
            return Result::Done;   /* nieuwere relay : onbekende soort */
        }
    }

    void OnLine(const char* line) {
        Line l;
        std::snprintf(l.m_Text, sizeof(l.m_Text), "%s", line);
        if (!s_In.Push(l) && !s_Dropped.exchange(true))
            Logging.Log("[botw-coop] post : wachtrij vol, de rest komt na opnieuw verbinden");
    }

    bool PopAck(char* out, std::size_t cap) {
        std::uint64_t id = 0;
        if (!s_Acks.Pop(id))
            return false;
        std::snprintf(out, cap, "MACK %016" PRIx64 "\n", id);
        return true;
    }

    void OnDisconnect() {
        g_Cap.store(false, std::memory_order_release);
        g_Others.store(false, std::memory_order_release);
        s_Dropped.store(false);
    }

    void Done(std::uint64_t id) {
        if (id != 0)
            s_Table.Done(id, coop::saves::ReadEvents().m_Committed);
    }

    void OnFrame() {
        const auto saves = coop::saves::ReadEvents();
        for (std::uint64_t id; (id = s_Table.TakeSaved(saves.m_Committed)) != 0;) {
            Logging.Log("[botw-coop] post : %016" PRIx64 " staat in de save, bevestigd", id);
            Ack(id);
        }
        static std::uint32_t s_Loaded = 0;
        if (saves.m_Loaded != s_Loaded) {
            s_Loaded = saves.m_Loaded;
            if (const int again = s_Table.Loaded(); again > 0)
                Logging.Log("[botw-coop] post : save geladen van voor %d bericht(en), opnieuw uitvoeren", again);
        }
        Line l;
        while (s_In.Pop(l)) {
            std::uint64_t id = 0;
            int end = 0;
            if (std::sscanf(l.m_Text, "MAIL %16" SCNx64 " %n", &id, &end) != 1 || id == 0 || end == 0)
                continue;
            const auto got = s_Table.Receive(id, l.m_Text + end);
            if (got == Table<96>::Got::AckAgain)
                Ack(id);
            else if (got != Table<96>::Got::Known)
                Logging.Log("[botw-coop] post : %016" PRIx64 " binnen%s (%.60s)", id, got == Table<96>::Got::Full ? ", GEEN PLEK" : "", l.m_Text + end);
        }
        if (coop::minigame_guard::Isolated())
            return; /* na het terugladen komt het alsnog */
        std::uint64_t after = 0;
        while (auto* slot = s_Table.NextOpen(after)) {
            after = slot->m_Order;
            const auto id = slot->m_Id;
            const Result result = Dispatch(id, slot->m_Line);
            if (result == Result::Done)
                Done(id);
            else if (result == Result::Busy && slot->m_State == State::Open)
                slot->m_State = State::Busy;
        }
    }

}
