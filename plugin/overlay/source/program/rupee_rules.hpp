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
        std::int32_t  m_Own;     /* RUPJ : eigen teller van deze spelstand (RUPW) ; RUP : deel dat na een Game Over blijft (RUPK) */
        bool          m_HaveOwn; /* RUPJ : die teller is bekend */
    };

    constexpr std::int32_t Clamp(std::int64_t v) {
        return v < 0 ? 0 : v > MaxRupees ? MaxRupees : static_cast<std::int32_t>(v);
    }

    enum class Step { Offline, Joined, Loaded, Rejoined, Sent, Same, Full };

    class Ledger {
    public:
        /*
         * Stand die nu in het spel staat. foreign : komt niet van ons spelen (andere spelstand, nieuw spel). sent : hoogste
         * volgnr dat echt verstuurd is. push(OutMsg) : false als de wachtrij vol is, dan volgende keer opnieuw.
         * sale : wat erbij kwam is voor verkochte spullen. paid : zoveel ging er naar iets dat van iedereen is (een fontein) ; dat
         * komt na een Game Over niet terug, want de fontein blijft open.
         */
        template <typename Push>
        constexpr Step Sample(std::uint32_t session, std::int32_t value, bool foreign, std::uint32_t sent, Push push, bool sale = false,
                              std::int32_t paid = 0) {
            if (foreign) {
                m_NetKnown = false;
                m_Fresh = false;
                m_Keep = 0;
                if (session == 0 || session != m_Session || value != m_Expected)
                    m_HaveTotal = false;
            } else if (value > m_Seen && !sale) {
                m_Keep += value - m_Seen; /* kist, opgeraapt, beloning : dat ligt er na een Game Over niet nog eens */
            }
            m_Seen = value;
            m_Keep -= paid;
            if (session == 0) {
                m_Session = 0;
                return Step::Offline;
            }
            if (m_Fresh) {
                /* Eigen save geladen : binnenkomen met de stand en de teller van die save, daarna wat er sindsdien veranderde. */
                if (!Join(session, m_Expected, m_Net, push))
                    return Step::Full;
                m_Fresh = m_HaveTotal = false;
                return SendDelta(value, push) == Step::Full ? Step::Full : Step::Loaded;
            }
            if (session != m_Session && m_HaveTotal) {
                /*
                 * Zelfde spel, nieuwe verbinding : de relay herkent het laatste gedeelde totaal en laat het zijne staan. Wat er
                 * zonder verbinding bij kwam of af ging volgt daarna als gewone verandering, met wat nooit verstuurd is.
                 */
                std::int32_t lost = 0, kept = 0;
                for (int i = 0; i < m_Count; i++)
                    if (m_Unacked[i].m_Seq > sent) {
                        lost += m_Unacked[i].m_Delta;
                        kept += m_Unacked[i].m_Keep;
                    }
                if (!Join(session, m_Total, m_Net - (lost - kept), push))
                    return Step::Full;
                m_Net -= lost - kept;
                m_Keep += kept;
                m_Expected -= lost;
                return SendDelta(value, push) == Step::Full ? Step::Full : Step::Rejoined;
            }
            if (session != m_Session || foreign) {
                m_NetKnown = false;
                if (!Join(session, value, 0, push)) {
                    m_Session = 0; /* volgende keer weer binnenkomen, geen verandering van maken */
                    return Step::Full;
                }
                m_Expected = value;
                m_HaveTotal = false;
                m_Keep = 0;
                return Step::Joined;
            }
            return SendDelta(value, push);
        }

        /*
         * De eigen teller : alles wat deze speler betaalde of met verkopen verdiende. De server houdt hem ook bij, en elke
         * spelstand bewaart hem. Na het laden draait de server het verschil terug, en niets van de anderen.
         */
        constexpr void Load(std::int32_t money, std::int32_t net) {
            m_Expected = m_Seen = money;
            m_Net = net;
            m_NetKnown = m_Fresh = true;
            m_HaveTotal = m_Pending = false;
            m_Count = 0;
            m_Keep = 0;
        }
        /* RUPN <net> <ack> : de teller van de server bij onze binnenkomst. Voor de RUPT die erop volgt. */
        constexpr void ReceiveNet(std::int32_t net, std::uint32_t ack) {
            if (m_Session == 0 || ack < m_JoinSeq)
                return;
            m_Net = net;
            for (int i = 0; i < m_Count; i++)
                if (m_Unacked[i].m_Seq > ack)
                    m_Net += m_Unacked[i].m_Delta - m_Unacked[i].m_Keep;
            m_NetKnown = true;
        }
        constexpr void ForgetNet() { m_NetKnown = false; }
        /* Teller die bij deze stand hoort ; onwaar : niet bekend. */
        constexpr bool Own(std::int32_t value, std::int32_t& net) const {
            net = m_Net + (value - m_Expected) - m_Keep - (value > m_Seen ? value - m_Seen : 0);
            return m_NetKnown;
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
            std::int32_t  m_Delta, m_Keep;
        };

        template <typename Push>
        constexpr bool Join(std::uint32_t session, std::int32_t value, std::int32_t net, Push push) {
            if (!push(OutMsg { 1, value, m_Seq + 1, session, net, m_NetKnown }))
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
            if (delta == 0 && m_Keep == 0) /* evenveel gevonden als betaald is ook een verandering : RUP 0 met RUPK */
                return Step::Same;
            if (m_Count >= MaxUnacked || !push(OutMsg { 0, delta, m_Seq + 1, m_Session, m_Keep, false }))
                return Step::Full;
            m_Unacked[m_Count++] = Change { ++m_Seq, delta, m_Keep };
            m_Net += delta - m_Keep;
            m_Keep = 0;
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
        std::int32_t m_Net = 0;       /* eigen teller, zie Load */
        std::int32_t m_Keep = 0;      /* gevonden geld dat nog niet gemeld is */
        bool m_NetKnown = false, m_Fresh = false; /* m_Fresh : eigen save geladen, nog niet binnen */
        bool m_HaveTotal = false, m_Pending = false;
    };

}
