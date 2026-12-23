#pragma once

#include <cstdint>

/*
 * Boekhouding van de gedeelde portemonnee (rupees.hpp), zonder spel en netwerk : tools/test_rupee_rules.cpp rekent hem na.
 * Elke eigen verandering gaat precies een keer naar de relay, ook rond een laadscherm, een volle wachtrij of een storing.
 */
namespace coop::rupees {

    constexpr std::int32_t MaxRupees = 999999;

    struct OutMsg {
        std::uint32_t m_Join;    /* 1 RUPJ, 0 RUP */
        std::int32_t  m_Value;   /* stand (RUPJ) of delta (RUP) */
        std::uint32_t m_Seq;
        std::uint32_t m_Session; /* verbinding waarvoor het bericht bedoeld is */
    };

    constexpr std::int32_t Clamp(std::int64_t v) {
        return v < 0 ? 0 : v > MaxRupees ? MaxRupees : static_cast<std::int32_t>(v);
    }

    enum class Step { Offline, Joined, Rejoined, Sent, Same, Full };

    class Ledger {
    public:
        /*
         * Stand die nu in het spel staat. foreign : komt niet van ons spelen (andere spelstand, nieuw spel). sent : hoogste
         * volgnr dat echt verstuurd is. push(OutMsg) : false als de wachtrij vol is, dan volgende keer opnieuw.
         */
        template <typename Push>
        constexpr Step Sample(std::uint32_t session, std::int32_t value, bool foreign, std::uint32_t sent, Push push) {
            if (foreign && (session == 0 || session != m_Session || value != m_Expected))
                m_HaveTotal = false;
            m_Seen = value;
            if (session == 0) {
                m_Session = 0;
                return Step::Offline;
            }
            if (session != m_Session && m_HaveTotal) {
                /*
                 * Zelfde spel, nieuwe verbinding : de relay herkent het laatste gedeelde totaal en laat het zijne staan. Wat er
                 * zonder verbinding bij kwam of af ging volgt daarna als gewone verandering, met wat nooit verstuurd is.
                 */
                std::int32_t lost = 0;
                for (int i = 0; i < m_Count; i++)
                    if (m_Unacked[i].m_Seq > sent)
                        lost += m_Unacked[i].m_Delta;
                if (!Join(session, m_Total, push))
                    return Step::Full;
                m_Expected -= lost;
                return SendDelta(value, push) == Step::Full ? Step::Full : Step::Rejoined;
            }
            if (session != m_Session || (foreign && value != m_Expected)) {
                if (!Join(session, value, push))
                    return Step::Full;
                m_Expected = value;
                m_HaveTotal = false;
                return Step::Joined;
            }
            return SendDelta(value, push);
        }

        /* RUPT <total> <ack>. */
        constexpr void Receive(std::int32_t total, std::uint32_t ack) {
            if (m_Session == 0 || ack < m_JoinSeq)
                return; /* totaal van voor onze binnenkomst */
            m_Total = total;
            m_Ack = ack;
            m_Pending = m_HaveTotal = true;
            int kept = 0;
            for (int i = 0; i < m_Count; i++)
                if (m_Unacked[i].m_Seq > ack)
                    m_Unacked[kept++] = m_Unacked[i];
            m_Count = kept;
        }

        /* Er is een totaal dat nog in het spel moet ; Target() is dan de stand die er hoort te staan. */
        constexpr bool Pending() const { return m_Pending; }
        constexpr std::int32_t Target() const {
            std::int64_t target = m_Total;
            for (int i = 0; i < m_Count; i++)
                target += m_Unacked[i].m_Delta;
            return Clamp(target);
        }
        constexpr void Written(std::int32_t value) {
            m_Expected = m_Seen = value;
            m_Pending = false;
        }

        constexpr std::int32_t Seen() const { return m_Seen; }
        constexpr std::int32_t Total() const { return m_Total; }
        constexpr std::uint32_t Ack() const { return m_Ack; }
        constexpr std::uint32_t Seq() const { return m_Seq; }
        constexpr int Unacked() const { return m_Count; }
        constexpr std::int32_t LastDelta() const { return m_LastDelta; }

    private:
        static constexpr int MaxUnacked = 64;
        struct Change {
            std::uint32_t m_Seq;
            std::int32_t  m_Delta;
        };

        template <typename Push>
        constexpr bool Join(std::uint32_t session, std::int32_t value, Push push) {
            if (!push(OutMsg { 1, value, m_Seq + 1, session }))
                return false;
            m_JoinSeq = ++m_Seq;
            m_Session = session;
            m_Count = 0;
            m_Pending = false;
            return true;
        }

        template <typename Push>
        constexpr Step SendDelta(std::int32_t value, Push push) {
            const std::int32_t delta = value - m_Expected;
            if (delta == 0)
                return Step::Same;
            if (m_Count >= MaxUnacked || !push(OutMsg { 0, delta, m_Seq + 1, m_Session }))
                return Step::Full;
            m_Unacked[m_Count++] = Change { ++m_Seq, delta };
            m_Expected = value;
            m_LastDelta = delta;
            return Step::Sent;
        }

        Change m_Unacked[MaxUnacked] = {};
        int m_Count = 0;
        std::uint32_t m_Session = 0, m_Seq = 0, m_JoinSeq = 0, m_Ack = 0;
        std::int32_t m_Expected = 0;  /* stand waarvan de relay weet of straks hoort */
        std::int32_t m_Seen = 0;      /* laatste stand in het spel, ook zonder verbinding */
        std::int32_t m_Total = 0;     /* laatste gedeelde totaal */
        std::int32_t m_LastDelta = 0;
        bool m_HaveTotal = false, m_Pending = false;
    };

}
