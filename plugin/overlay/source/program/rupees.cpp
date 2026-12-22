#include "rupees.hpp"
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
        constexpr std::int32_t MaxRupees = 999999;
        constexpr int Interval = 15; /* beelden : ~0,5 s bij 30 beelden/s */

        /* Speldraad -> netwerkdraad. */
        struct OutMsg {
            std::uint32_t m_Join;    /* 1 RUPJ, 0 RUP */
            std::int32_t  m_Value;   /* stand (RUPJ) of delta (RUP) */
            std::uint32_t m_Seq;
            std::uint32_t m_Session; /* verbinding waarvoor het bericht bedoeld is */
        };
        coop::flags::Queue<OutMsg> s_Out;

        /* Netwerkdraad : huidige verbinding (0 = geen), laatst ontvangen RUPT (ack << 32 | totaal) en een teller. */
        std::atomic<std::uint32_t> s_Session { 0 };
        std::uint32_t s_SessionCounter = 0;
        std::atomic<std::uint64_t> s_In { 0 };
        std::atomic<std::uint32_t> s_InCount { 0 };

        /* Speldraad. */
        struct Unacked {
            std::uint32_t m_Seq;
            std::int32_t  m_Delta;
        };
        constexpr int MaxUnacked = 64;
        Unacked s_Unacked[MaxUnacked];
        int s_NumUnacked = 0;

        std::uint64_t s_Frames = 0;
        std::uint32_t s_Seq = 0;
        std::uint32_t s_JoinSeq = 0;
        std::uint32_t s_JoinedSession = 0;
        std::uint32_t s_AnnouncedSession = 0;
        std::int32_t  s_Expected = 0;    /* E : laatst gelezen of geschreven stand */
        std::uint64_t s_Revision = 0;
        bool s_OutOfWorld = true;
        std::uint32_t s_InSeen = 0;
        bool s_HaveIn = false;
        std::int32_t s_InTotal = 0;
        std::uint32_t s_InAck = 0;
        int s_Logs = 0;

        constexpr int MaxLogs = 300;

        std::int32_t Clamp(std::int64_t v) {
            return v < 0 ? 0 : v > MaxRupees ? MaxRupees : static_cast<std::int32_t>(v);
        }

        bool Join(std::uint32_t session, std::int32_t value) {
            const std::uint32_t seq = s_Seq + 1;
            if (!s_Out.Push(OutMsg { 1, value, seq, session }))
                return false;
            s_Seq = seq;
            s_JoinSeq = seq;
            s_JoinedSession = session;
            s_NumUnacked = 0;
            s_HaveIn = false;
            s_Expected = value;
            Logging.Log("[botw-coop] rupees : binnenkomst in de gedeelde portemonnee met %d (volgnr %u)", value, seq);
            return true;
        }

        /* Eigen verandering versturen ; false als de wachtrij vol is (dan opnieuw bij de volgende ronde). */
        bool SendDelta(std::int32_t value) {
            const std::int32_t delta = value - s_Expected;
            if (delta == 0)
                return true;
            if (s_NumUnacked >= MaxUnacked)
                return false;
            const std::uint32_t seq = s_Seq + 1;
            if (!s_Out.Push(OutMsg { 0, delta, seq, s_JoinedSession }))
                return false;
            s_Seq = seq;
            s_Unacked[s_NumUnacked++] = Unacked { seq, delta };
            s_Expected = value;
            if (s_Logs < MaxLogs) {
                s_Logs++;
                Logging.Log("[botw-coop] rupees : eigen verandering %+d (stand %d, volgnr %u)", delta, value, seq);
            }
            return true;
        }

        void DropAcked(std::uint32_t ack) {
            int kept = 0;
            for (int i = 0; i < s_NumUnacked; i++)
                if (s_Unacked[i].m_Seq > ack)
                    s_Unacked[kept++] = s_Unacked[i];
            s_NumUnacked = kept;
        }

    }

    void OnFrame() {
        if (!g_ShareRupees || ++s_Frames % Interval != 0)
            return;
        if (!coop::game::IsWorldReady()) {
            s_OutOfWorld = true;
            return;
        }
        const auto revision = coop::game::ReadLoadedStage().m_Revision;
        std::int32_t current = 0;
        if (revision == 0 || !coop::flags::ReadSavedS32(RupeeHash, current) || current < 0 || current > MaxRupees)
            return;

        const std::uint32_t session = s_Session.load(std::memory_order_acquire);
        if (session == 0) {
            s_JoinedSession = 0;
            return;
        }
        /* Terug in de wereld (laadscherm, andere save) met een stand die niet van ons komt : opnieuw binnenkomen. */
        const bool reentered = s_OutOfWorld || revision != s_Revision;
        s_OutOfWorld = false;
        s_Revision = revision;
        if (session != s_JoinedSession || (reentered && current != s_Expected)) {
            Join(session, current);
            return;
        }
        SendDelta(current);

        if (const std::uint32_t count = s_InCount.load(std::memory_order_acquire); count != s_InSeen) {
            s_InSeen = count;
            const std::uint64_t packed = s_In.load(std::memory_order_acquire);
            s_InTotal = static_cast<std::int32_t>(packed & 0xffffffffu);
            s_InAck = static_cast<std::uint32_t>(packed >> 32);
            s_HaveIn = true;
        }
        if (!s_HaveIn)
            return;
        if (s_InAck < s_JoinSeq) {
            s_HaveIn = false; /* totaal van voor onze binnenkomst */
            return;
        }
        DropAcked(s_InAck);
        if (coop::cutscene::IsEventActive() || coop::saves::SaveBusy())
            return; /* later schrijven ; de RUPT blijft bewaard */
        std::int64_t target = s_InTotal;
        for (int i = 0; i < s_NumUnacked; i++)
            target += s_Unacked[i].m_Delta;
        const std::int32_t value = Clamp(target);
        if (value != current) {
            if (!coop::flags::WriteSavedS32(RupeeHash, current, value))
                return;
            if (s_Logs < MaxLogs) {
                s_Logs++;
                Logging.Log("[botw-coop] rupees : gedeeld totaal %d (ack %u, %d onbevestigd) : stand %d -> %d",
                    s_InTotal, s_InAck, s_NumUnacked, current, value);
            }
        }
        s_Expected = value;
        s_HaveIn = false;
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
            if (len > 0 && static_cast<std::size_t>(len) < size)
                return len;
        }
        return 0;
    }

}
