#include "rupees.hpp"
#include "rupee_rules.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "flags.hpp"
#include "game.hpp"
#include "notify.hpp"
#include "saves.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstdio>
#include <cstring>

namespace coop::rupees {

    namespace {

        constexpr std::uint32_t Crc32(const char* s) {
            std::uint32_t crc = 0xffffffffu;
            for (; *s; ++s) {
                crc ^= static_cast<std::uint8_t>(*s);
                for (int k = 0; k < 8; k++)
                    crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
            }
            return ~crc;
        }

        constexpr std::uint32_t RupeeHash = Crc32("CurrentRupee");
        constexpr int Interval = 15; /* beelden : ~0,5 s bij 30 beelden/s */

        /* Speldraad -> netwerkdraad. */
        coop::flags::Queue<OutMsg> s_Out;

        /* Netwerkdraad : huidige verbinding (0 = geen), laatst ontvangen RUPT (ack << 32 | totaal) en een teller. */
        std::atomic<std::uint32_t> s_Session { 0 };
        std::uint32_t s_SessionCounter = 0;
        std::atomic<std::uint64_t> s_In { 0 };
        std::atomic<std::uint32_t> s_InCount { 0 };
        std::atomic<std::uint32_t> s_SentSeq { 0 }; /* hoogste volgnr dat de deur uit is */

        /* Speldraad. */
        Ledger s_Ledger;
        std::uint64_t s_Frames = 0;
        std::uint32_t s_AnnouncedSession = 0;
        std::uint64_t s_Revision = 0;
        std::uint32_t s_Load = 0;        /* spelstand waar de wereld van nu bij hoort */
        bool s_NewLoad = true;           /* er is een andere spelstand geladen sinds de laatst gelezen stand */
        bool s_OutOfWorld = true;
        std::uint32_t s_InSeen = 0;
        int s_Logs = 0;

        constexpr int MaxLogs = 300;

        bool ReadMoney(std::int32_t& value) {
            return coop::flags::ReadSavedS32(RupeeHash, value) && value >= 0 && value <= MaxRupees;
        }

        Step Take(std::uint32_t session, std::int32_t value, bool foreign) {
            const Step step = s_Ledger.Sample(session, value, foreign, s_SentSeq.load(std::memory_order_acquire),
                [](const OutMsg& m) { return s_Out.Push(m); });
            if (step == Step::Joined)
                Logging.Log("[botw-coop] rupees : binnenkomst in de gedeelde portemonnee met %d (volgnr %u)", value, s_Ledger.Seq());
            else if (step == Step::Rejoined)
                Logging.Log("[botw-coop] rupees : opnieuw verbonden, laatste gedeelde totaal %d, stand nu %d (volgnr %u)",
                    s_Ledger.Total(), value, s_Ledger.Seq());
            else if (step == Step::Sent && s_Logs < MaxLogs) {
                s_Logs++;
                Logging.Log("[botw-coop] rupees : eigen verandering %+d (stand %d, volgnr %u)", s_Ledger.LastDelta(), value, s_Ledger.Seq());
            }
            return step;
        }

    }

    void OnFrame() {
        if (!g_ShareRupees)
            return;
        const std::uint32_t session = s_Session.load(std::memory_order_acquire);
        std::uint32_t load = 0;
        coop::saves::KorokMark(load);
        const bool ready = coop::game::IsWorldReady();
        std::int32_t current = 0;
        if (!ready || load != s_Load) {
            /* De wereld gaat weg : wat er sinds de vorige ronde verdiend of betaald is telt nog mee. Wordt er een spelstand
               geladen, dan niet : die kan er al (half) in staan. */
            if (!s_OutOfWorld && load == s_Load && ReadMoney(current))
                Take(session, current, false);
            s_OutOfWorld = true;
            s_NewLoad |= load != s_Load;
            if (!ready)
                s_Load = load; /* pas buiten de wereld : de teller loopt al voor het laadscherm op */
            return;
        }
        if (++s_Frames % Interval != 0)
            return;
        const auto revision = coop::game::ReadLoadedStage().m_Revision;
        if (revision == 0 || !ReadMoney(current))
            return;

        /* Terug in de wereld met een stand die niet van ons komt (andere save, nieuw spel) : opnieuw binnenkomen. */
        const bool reentered = s_OutOfWorld || revision != s_Revision;
        const bool foreign = s_NewLoad || (reentered && current != s_Ledger.Seen());
        s_OutOfWorld = s_NewLoad = false;
        s_Revision = revision;
        const Step step = Take(session, current, foreign);
        if (step == Step::Offline || step == Step::Joined || step == Step::Rejoined)
            return;

        if (const std::uint32_t count = s_InCount.load(std::memory_order_acquire); count != s_InSeen) {
            s_InSeen = count;
            const std::uint64_t packed = s_In.load(std::memory_order_acquire);
            s_Ledger.Receive(static_cast<std::int32_t>(packed & 0xffffffffu), static_cast<std::uint32_t>(packed >> 32));
        }
        if (!s_Ledger.Pending() || step == Step::Full /* onze eigen verandering is nog niet weg */
            || coop::cutscene::IsEventActive() || coop::saves::SaveBusy())
            return; /* later schrijven ; het totaal blijft bewaard */
        const std::int32_t value = s_Ledger.Target();
        if (value != current) {
            if (!coop::flags::WriteSavedS32(RupeeHash, current, value))
                return;
            if (s_Logs < MaxLogs) {
                s_Logs++;
                Logging.Log("[botw-coop] rupees : gedeeld totaal %d (ack %u, %d onbevestigd) : stand %d -> %d",
                    s_Ledger.Total(), s_Ledger.Ack(), s_Ledger.Unacked(), current, value);
            }
        }
        s_Ledger.Written(value);
        if (s_AnnouncedSession != session) {
            s_AnnouncedSession = session;
            char msg[48];
            std::snprintf(msg, sizeof(msg), coop::config::Tr("Rupees gedeeld: %d", "Rupees shared: %d"), static_cast<int>(value));
            coop::notify::Post(msg, coop::notify::TagExtra);
            Logging.Log("[botw-coop] rupees : eerste synchronisatie, gedeelde stand %d", value);
        }
    }

    void OnConnected() {
        if (++s_SessionCounter == 0)
            ++s_SessionCounter;
        s_Session.store(s_SessionCounter, std::memory_order_release);
    }

    void OnDisconnected() {
        s_Session.store(0, std::memory_order_release);
    }

    bool OnLine(const char* line) {
        if (std::strncmp(line, "RUPT ", 5) != 0)
            return false;
        int total = -1;
        unsigned ack = 0;
        int end = 0;
        if (!g_ShareRupees || s_Session.load(std::memory_order_relaxed) == 0
            || std::sscanf(line, "RUPT %d %u%n", &total, &ack, &end) != 2 || line[end] != '\0'
            || total < 0 || total > MaxRupees)
            return true;
        s_In.store((static_cast<std::uint64_t>(ack) << 32) | static_cast<std::uint32_t>(total), std::memory_order_release);
        s_InCount.fetch_add(1, std::memory_order_acq_rel);
        return true;
    }

    int TakeLine(char* out, std::size_t size) {
        OutMsg m {};
        while (s_Out.Pop(m)) {
            if (m.m_Session != s_Session.load(std::memory_order_relaxed))
                continue; /* van een eerdere verbinding : de binnenkomst stuurt de stand opnieuw */
            const int len = std::snprintf(out, size, m.m_Join ? "RUPJ %d %u\n" : "RUP %d %u\n",
                static_cast<int>(m.m_Value), static_cast<unsigned>(m.m_Seq));
            if (len > 0 && static_cast<std::size_t>(len) < size) {
                s_SentSeq.store(m.m_Seq, std::memory_order_release);
                return len;
            }
        }
        return 0;
    }

}
