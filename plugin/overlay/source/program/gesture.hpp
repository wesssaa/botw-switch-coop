#pragma once

#include <atomic>
#include <cstdint>

/*
 * Kleine gebaren tussen twee spelers die bij elkaar staan. Onze eigen Link speelt een gebaar dat hij in gesprekken ook maakt ;
 * de partner ziet het vanzelf, want elke reeks van Link gaat al als ACT naar zijn pop (anim_state.cpp), ook bij nl.7.14.
 *
 * - HandOver : voorwerp gegeven of gekregen (transfers.cpp), of net de partner overeind geholpen (net_probe.cpp) ;
 * - Hello : de partner is er weer (een minuut weg of ver weg, nu vlakbij), hij kijkt met de camera of verrekijker naar ons, of hij
 *   fluit onze kant op ;
 * - Nod : samen een gevecht gewonnen, wapens weg.
 *
 * Alleen als Link gewoon stil staat met niets in zijn handen : nooit in een gevecht, val, sprong, klim, zwempartij, menu of
 * filmpje, en dan vervalt het. Er worden geen knoppen tegengehouden : lopen, slaan of springen breekt het gebaar meteen af.
 * gestures=0 in romfs/botw-coop.txt zet het uit.
 */
namespace coop::gesture {

    enum class Kind : std::uint8_t { None, HandOver, Hello, Nod };

    constexpr bool OwnLink = true;             /* onwaar : onze eigen Link doet niets, alleen zijn pop bij de partner */
    constexpr float NearM = 8.0f;              /* verder weg ziet niemand het */
    constexpr float PhotoM = 20.0f;
    constexpr float FarM = 100.0f;
    constexpr std::uint64_t AwayMs = 60000;    /* zo lang weg voor een begroeting */
    constexpr std::uint64_t StillMs = 300;     /* zo lang stond hij al stil */
    constexpr std::uint64_t PhotoMs = 700;     /* zo lang gericht, geen toevallige zwaai langs ons */
    constexpr std::uint64_t PhotoAgainMs = 20000;
    constexpr std::uint64_t WhistleMs = 300;   /* fluiten hoort hij meteen */
    constexpr float FightM = 25.0f;            /* zo dichtbij vocht hij mee */
    constexpr std::uint64_t FightMs = 4000, CalmMs = 2000; /* een echt gevecht, en daarna geen vijand meer in de buurt */

    constexpr const char* Sequence(Kind kind) { return kind == Kind::HandOver ? "TalkHandOver" : kind == Kind::Nod ? "TalkYes" : "TalkHello"; }
    /* Tot de hand weer omlaag gaat. De rest van de clip (66 en 40 beelden) is de gesprekshouding met de handen in de zij, en bij
       HandOver vanaf beeld 28 nog een gebaar met de andere hand (gemeten in Player_Animation). Zelfde tijden bij de pop. */
    constexpr std::uint64_t LengthMs(Kind kind) { return kind == Kind::HandOver ? 930 : kind == Kind::Nod ? 730 : 1000; }
    /* Zo lang mag het wachten tot Link stilstaat of het menu dicht is. */
    constexpr std::uint64_t WaitMs(Kind kind) { return kind == Kind::HandOver ? 4000 : kind == Kind::Nod ? 15000 : 2000; } /* Nod : eerst het wapen weg */

    /* De partner was lang genoeg weg en staat nu vlakbij : een keer waar. */
    class Reunion {
    public:
        constexpr bool Step(std::uint64_t now, bool seen, float distance) {
            if (!seen || distance > FarM) {
                if (m_AwaySince == 0)
                    m_AwaySince = now | 1;
                m_Long |= now - m_AwaySince >= AwayMs && now > m_AwaySince;
                return false;
            }
            m_AwaySince = 0;
            if (!m_Long || distance > NearM)
                return false;
            m_Long = false;
            return true;
        }
    private:
        std::uint64_t m_AwaySince = 0;
        bool m_Long = false;
    };

    /* Kijkt iemand met deze matrix (3x4, voorkant = derde kolom) onze kant op ? Binnen 30 graden, hoogte telt niet. */
    constexpr bool LooksAt(const float (&m)[12], const float (&us)[3]) {
        const float dx = us[0] - m[3], dz = us[2] - m[11], fx = m[2], fz = m[10];
        const float dot = dx * fx + dz * fz, d2 = (dx * dx + dz * dz) * (fx * fx + fz * fz);
        return dot > 0.0f && d2 > 0.0f && dot * dot >= 0.75f * d2;
    }

    /* Gericht houden : een keer waar na PhotoMs, en pas na PhotoAgainMs opnieuw. */
    class Photo {
    public:
        constexpr explicit Photo(std::uint64_t holdMs = PhotoMs) : m_HoldMs(holdMs) {}
        constexpr bool Step(std::uint64_t now, bool aimed) {
            if (!aimed) {
                m_Since = 0;
                return false;
            }
            if (m_Since == 0)
                m_Since = now | 1;
            if (now < m_Since + m_HoldMs || (m_Last != 0 && now - m_Last < PhotoAgainMs))
                return false;
            m_Last = now;
            return true;
        }
    private:
        std::uint64_t m_HoldMs, m_Since = 0, m_Last = 0;
    };

    /* Samen gevochten en gewonnen : een keer waar als het rustig is. down : hoeveel vijanden er tot nu toe vielen. */
    class Fight {
    public:
        constexpr bool Step(std::uint64_t now, bool enemy, bool together, std::uint32_t down) {
            if (enemy) {
                if (m_Since == 0) {
                    m_Since = now | 1;
                    m_Down = down;
                    m_Together = false;
                }
                m_Together |= together;
                m_Last = now;
                return false;
            }
            if (m_Since == 0 || now < m_Last + CalmMs)
                return false;
            const bool won = m_Last >= m_Since + FightMs && m_Together && together && down != m_Down;
            m_Since = 0;
            return won;
        }
    private:
        std::uint64_t m_Since = 0, m_Last = 0;
        std::uint32_t m_Down = 0;
        bool m_Together = false;
    };
    /* Vijanden die in onze wereld vielen, door ons of door de partner (enemy_life.cpp). */
    inline std::atomic<std::uint32_t> g_EnemiesDown { 0 };

    /* Vraag een gebaar aan ; elke draad. Een nieuwe vraag vervangt een die nog wacht. */
    void Request(Kind kind);

    /* Fil du jeu, a chaque image. */
    void OnFrame();

}
