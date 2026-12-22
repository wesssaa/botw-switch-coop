#pragma once

#include <cstdint>

/*
 * Vloeiend volgen van een voorwerp dat de partner vasthoudt (rune_share.cpp). De zender zet zijn eigen kloktijd bij elke
 * stand ; de ontvanger speelt die standen met een kleine, meegroeiende vertraging af en rekent ertussenin. Zonder
 * afhankelijkheden, zodat het tijdens het compileren na te rekenen is (tools/test_rune_stream.cpp).
 */
namespace coop::rune_stream {

    constexpr float MinDelayMs = 45.0f, MaxDelayMs = 160.0f;
    constexpr std::uint32_t StepMs = 34;      /* een beeld : na stilstand begint de beweging pas een beeld voor de nieuwe stand */
    constexpr std::uint32_t MaxStepMs = 150;  /* langer niets : dan lag het voorwerp stil (herhaling 4x per s) */

    /* Wortel zonder <cmath>, bruikbaar in constexpr ; hier alleen voor lengtes van assen (0..1). */
    constexpr float Root(float x) {
        if (!(x > 0.0f))
            return 0.0f;
        float r = 1.0f;
        for (int i = 0; i < 12; i++)
            r = 0.5f * (r + x / r);
        return r;
    }

    /* Tussenstand : plek recht, draaiing per as gemengd en weer haaks gemaakt. m : 3x4, rijen. */
    constexpr void Mix(const float (&a)[12], const float (&b)[12], float k, float (&out)[12]) {
        for (int i = 0; i < 12; i++)
            out[i] = a[i] + (b[i] - a[i]) * k;
        float x[3] = { out[0], out[4], out[8] }, y[3] = { out[1], out[5], out[9] };
        const float lx = Root(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
        float ly = 0.0f;
        if (lx > 0.2f) {
            for (float& v : x)
                v /= lx;
            const float d = x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
            for (int i = 0; i < 3; i++)
                y[i] -= x[i] * d;
            ly = Root(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
        }
        if (ly < 0.2f) { /* bijna een halve slag in een stap : niets zinnigs tussenin */
            for (int i = 0; i < 12; i++)
                out[i] = i % 4 == 3 ? out[i] : b[i];
            return;
        }
        for (float& v : y)
            v /= ly;
        const float z[3] = { x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0] };
        for (int r = 0; r < 3; r++) {
            out[r * 4] = x[r];
            out[r * 4 + 1] = y[r];
            out[r * 4 + 2] = z[r];
        }
    }

    class Stream {
    public:
        /* sentMs : klok van de zender (32 bits, mag rondlopen) ; nowMs : onze klok bij ontvangst. */
        constexpr void Push(std::uint32_t sentMs, const float (&m)[12], std::uint64_t nowMs) {
            const std::uint32_t offset = static_cast<std::uint32_t>(nowMs) - sentMs;
            if (m_Count == 0) {
                m_Offset = offset;
            } else {
                const std::uint32_t gap = sentMs - Last().m_Sent;
                if (static_cast<std::int32_t>(gap) <= 0)
                    return; /* oud of dubbel */
                /* De snelste reis telt als nul ; heel langzaam omhoog, want de klokken lopen niet precies gelijk. */
                const auto late = static_cast<std::int32_t>(offset - m_Offset);
                if (late < 0) {
                    m_Offset = offset;
                } else if (late > 0 && ++m_Slow >= 32) {
                    m_Slow = 0;
                    m_Offset++;
                }
                const float lateMs = late > 0 ? static_cast<float>(late > 400 ? 400 : late) : 0.0f;
                m_JitterMs += (lateMs - m_JitterMs) * (lateMs > m_JitterMs ? 0.5f : 0.03f);
                if (gap > MaxStepMs) {
                    Sample still = Last();
                    still.m_Sent = sentMs - StepMs;
                    Add(still);
                }
            }
            Sample s;
            s.m_Sent = sentMs;
            for (int i = 0; i < 12; i++)
                s.m_Mtx[i] = m[i];
            Add(s);
        }

        /* Een keer per beeld. velocity in m/s. Onwaar zolang er niets ontvangen is. */
        constexpr bool At(std::uint64_t nowMs, float (&out)[12], float (&velocity)[3]) {
            velocity[0] = velocity[1] = velocity[2] = 0.0f;
            if (m_Count == 0)
                return false;
            float want = MinDelayMs + m_JitterMs * 1.25f;
            want = want > MaxDelayMs ? MaxDelayMs : want;
            const float step = want - m_DelayMs;
            m_DelayMs += step > 3.0f ? 3.0f : step < -0.5f ? -0.5f : step; /* een sprong zou zichtbaar schokken */
            const std::uint32_t t = static_cast<std::uint32_t>(nowMs) - m_Offset - static_cast<std::uint32_t>(m_DelayMs);
            int i = m_Count - 1;
            while (i > 0 && static_cast<std::int32_t>(t - m_Ring[i].m_Sent) < 0)
                i--;
            const Sample& a = m_Ring[i];
            const auto past = static_cast<std::int32_t>(t - a.m_Sent);
            if (i == m_Count - 1 || past <= 0) {
                for (int k = 0; k < 12; k++)
                    out[k] = a.m_Mtx[k];
                return true;
            }
            const Sample& b = m_Ring[i + 1];
            const float span = static_cast<float>(b.m_Sent - a.m_Sent);
            Mix(a.m_Mtx, b.m_Mtx, static_cast<float>(past) / span, out);
            for (int k = 0; k < 3; k++)
                velocity[k] = (b.m_Mtx[k * 4 + 3] - a.m_Mtx[k * 4 + 3]) * 1000.0f / span;
            return true;
        }

        constexpr float DelayMs() const { return m_DelayMs; }

    private:
        struct Sample {
            std::uint32_t m_Sent = 0;
            float m_Mtx[12] = {};
        };
        static constexpr int Size = 12;

        constexpr const Sample& Last() const { return m_Ring[m_Count - 1]; }
        constexpr void Add(const Sample& s) {
            if (m_Count == Size) {
                for (int i = 1; i < Size; i++)
                    m_Ring[i - 1] = m_Ring[i];
                m_Count--;
            }
            m_Ring[m_Count++] = s;
        }

        Sample m_Ring[Size] {};
        int m_Count = 0;
        int m_Slow = 0;
        std::uint32_t m_Offset = 0;
        float m_JitterMs = 0.0f;
        float m_DelayMs = MinDelayMs;
    };

}
