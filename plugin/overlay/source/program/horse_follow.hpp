#pragma once

#include <cstdint>

#include "rune_stream.hpp"

/*
 * Regels voor het paard van de partner (horse.cpp), zonder afhankelijkheden : na te rekenen tijdens het compileren
 * (tools/test_horse_follow.cpp).
 */
namespace coop::horse_follow {

    constexpr float FarM = 8.0f;            /* verder in een keer : verplaatst (gefloten, geladen), niet gelopen */
    constexpr float NearM = 60.0f;          /* zo dichtbij hoort een paard dat er nog is geladen te zijn (schatting) */

    constexpr float DistanceSq(const float (&a)[12], const float (&b)[12]) {
        const float x = a[3] - b[3], y = a[7] - b[7], z = a[11] - b[11];
        return x * x + y * y + z * z;
    }

    /*
     * Vloeiend van stand naar stand. De plek komt hoogstens 5 keer per seconde binnen : de weg ernaartoe duurt net zo lang als
     * de tijd tot de volgende, dus het paard loopt met een gelijke snelheid door in plaats van te schokken.
     */
    class Glide {
    public:
        constexpr void Reset(const float (&m)[12]) {
            Copy(m, m_From);
            Copy(m, m_To);
            m_Start = m_Last = 0;
            m_Ms = 0.0f;
            m_Speed = 0.0f;
        }

        constexpr void Push(const float (&m)[12], std::uint64_t nowMs) {
            float at[12] = {};
            At(nowMs, at);
            const std::uint64_t gap = nowMs - m_Last;
            m_Ms = 1.15f * (gap < 100 ? 100.0f : gap > 300 ? 300.0f : static_cast<float>(gap));
            const float d = DistanceSq(at, m);
            Copy(d > FarM * FarM ? m : at, m_From);
            Copy(m, m_To);
            m_Speed = d > FarM * FarM ? 0.0f : coop::rune_stream::Root(d / (FarM * FarM)) * FarM * 1000.0f / m_Ms;
            m_Start = m_Last = nowMs;
        }

        /* Snelheid in m/s ; 0 als het paard er is. */
        constexpr float At(std::uint64_t nowMs, float (&out)[12]) const {
            const float k = m_Ms > 0.0f ? static_cast<float>(nowMs - m_Start) / m_Ms : 1.0f;
            if (k >= 1.0f) {
                Copy(m_To, out);
                return 0.0f;
            }
            coop::rune_stream::Mix(m_From, m_To, k, out);
            return m_Speed;
        }

    private:
        static constexpr void Copy(const float (&a)[12], float (&b)[12]) {
            for (int i = 0; i < 12; i++)
                b[i] = a[i];
        }

        float m_From[12] {}, m_To[12] {};
        std::uint64_t m_Start = 0, m_Last = 0;
        float m_Ms = 0.0f, m_Speed = 0.0f;
    };

    /*
     * Eigen paard niet (meer) geladen : blijft de laatste plek gelden ? Ver weg wel, het spel zet een paard met zadel en teugels
     * daar weer neer. Staat Link erbij en is het er niet, dan is het echt weg (stal, verdwenen). Een wild paard verdwijnt altijd.
     */
    class Watch {
    public:
        static constexpr int WildScans = 10, LostScans = 40, LoadScans = 120;   /* metingen, 7 tot 10 per seconde */

        constexpr void Seen() { m_Lost = 0; m_Loaded = false; }
        constexpr void Loading() { m_Lost = 0; m_Loaded = true; }

        /* Elke meting dat het paard er niet is. onwaar : vergeten. */
        constexpr bool Keep(bool tacked, float distanceSq) {
            if (tacked && distanceSq > NearM * NearM) {
                m_Lost = 0;
                return true;
            }
            return ++m_Lost <= (!tacked ? WildScans : m_Loaded ? LoadScans : LostScans);
        }

    private:
        int m_Lost = 0;
        bool m_Loaded = false;
    };

}
