#pragma once

#include "minigame_rules.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>

/*
 * Boogschieten, zonder spel te testen (tools/test_minigame_archery.cpp). Acht golven van acht doelen in twee minuten. Welk doel wanneer
 * waar staat hangt alleen af van het nummer en de klok : zo staat alles bij iedereen op dezelfde plek zonder dat er iets over hoeft.
 */
namespace coop::minigame_archery {

    constexpr const char GameId[] = "boog1";           /* vast, zie minigame::Info */

    enum class Kind : std::uint8_t { Board, Balloon, Big, Count };
    constexpr int KindCount = static_cast<int>(Kind::Count);

    /* Eigen modellen zonder AI, natuurkunde of leven (tools/build_puppet.py). */
    constexpr const char* Actors[KindCount] = { "CoopTarget_Board", "CoopTarget_Balloon", "CoopTarget_Big" };

    /* Elk vak houdt al die tijd hetzelfde model en dezelfde punten ; alleen de plek is elke golf een andere. */
    struct Slot { Kind m_Kind; int m_Points; };
    constexpr int SlotCount = 8, WaveCount = 8, TargetCount = SlotCount * WaveCount;
    constexpr Slot Slots[SlotCount] = {
        { Kind::Board, 2 }, { Kind::Board, 2 }, { Kind::Board, 2 }, { Kind::Board, 3 },         /* 18 tot 34 m, en 41 tot 45 m */
        { Kind::Balloon, 3 }, { Kind::Balloon, 5 }, { Kind::Big, 2 }, { Kind::Board, 4 },        /* 30 m, 50 m, 90 tot 105 m, 65 tot 80 m */
    };

    struct Spot {
        float m_Pos[3];
        float m_Swing;          /* zover gaat hij heen en weer, dwars op de kijkrichting */
    };

    /*
     * Heuvel in West-Necluda bij de Duelbergen, met uitzicht over het dal : geen vijanden binnen 187 m (kaartgegevens). Uitgerekend met de
     * hoogtekaart van het spel : vanaf elke startplek vrij zicht, geen twee doelen achter elkaar. In het spel nog niet gezien.
     */
    constexpr float Stand[3] = { 1680.0f, 142.2f, 1645.0f };   /* op onze boogbaan ; de heuvel zelf is 140,9 */
    constexpr float StandYaw = 2.0944f;
    constexpr Spot Spots[TargetCount] = {
        { { 1695.6f, 142.3f, 1636.0f }, 0.0f }, { { 1697.9f, 138.2f, 1618.5f }, 0.0f }, { { 1698.5f, 138.6f, 1621.9f }, 0.0f }, { { 1713.2f, 137.0f, 1615.9f }, 0.0f },
        { { 1698.0f, 146.0f, 1623.7f }, 4.0f }, { { 1717.8f, 140.1f, 1609.4f }, 5.0f }, { { 1769.1f, 134.7f, 1606.4f }, 0.0f }, { { 1737.5f, 134.4f, 1600.7f }, 0.0f },
        { { 1697.9f, 140.9f, 1637.7f }, 0.0f }, { { 1698.9f, 141.3f, 1631.3f }, 0.0f }, { { 1703.6f, 138.0f, 1619.6f }, 0.0f }, { { 1714.3f, 137.1f, 1616.0f }, 0.0f },
        { { 1709.5f, 143.3f, 1641.9f }, 4.0f }, { { 1718.6f, 139.6f, 1604.7f }, 5.0f }, { { 1764.7f, 137.7f, 1596.1f }, 0.0f }, { { 1734.8f, 133.9f, 1593.9f }, 0.0f },
        { { 1694.1f, 140.4f, 1629.3f }, 0.0f }, { { 1703.6f, 139.3f, 1627.1f }, 0.0f }, { { 1698.0f, 139.4f, 1620.7f }, 0.0f }, { { 1711.8f, 137.4f, 1617.6f }, 0.0f },
        { { 1703.9f, 142.9f, 1622.4f }, 4.0f }, { { 1730.9f, 138.3f, 1630.5f }, 5.0f }, { { 1768.5f, 139.9f, 1595.2f }, 0.0f }, { { 1735.8f, 136.2f, 1607.2f }, 0.0f },
        { { 1693.7f, 141.4f, 1631.4f }, 0.0f }, { { 1696.5f, 138.5f, 1620.8f }, 0.0f }, { { 1698.8f, 139.3f, 1621.6f }, 0.0f }, { { 1711.9f, 137.7f, 1618.9f }, 0.0f },
        { { 1703.2f, 145.5f, 1632.1f }, 4.0f }, { { 1725.9f, 138.9f, 1621.6f }, 5.0f }, { { 1775.9f, 136.1f, 1619.9f }, 0.0f }, { { 1739.9f, 136.2f, 1600.5f }, 0.0f },
        { { 1695.5f, 142.1f, 1632.5f }, 0.0f }, { { 1699.0f, 138.6f, 1620.6f }, 0.0f }, { { 1704.5f, 137.9f, 1619.2f }, 0.0f }, { { 1714.7f, 136.7f, 1614.2f }, 0.0f },
        { { 1704.3f, 145.6f, 1629.6f }, 4.0f }, { { 1730.7f, 137.7f, 1624.7f }, 5.0f }, { { 1744.4f, 138.5f, 1578.4f }, 0.0f }, { { 1739.2f, 134.3f, 1604.4f }, 3.0f },
        { { 1694.6f, 139.8f, 1625.1f }, 0.0f }, { { 1702.3f, 140.1f, 1636.9f }, 0.0f }, { { 1702.4f, 138.3f, 1620.9f }, 0.0f }, { { 1712.5f, 136.8f, 1615.0f }, 0.0f },
        { { 1709.1f, 143.5f, 1629.4f }, 4.0f }, { { 1723.9f, 138.5f, 1617.1f }, 5.0f }, { { 1787.4f, 140.1f, 1620.3f }, 0.0f }, { { 1726.4f, 137.7f, 1594.1f }, 3.0f },
        { { 1698.9f, 140.7f, 1637.8f }, 0.0f }, { { 1696.3f, 138.6f, 1620.9f }, 0.0f }, { { 1705.5f, 139.1f, 1626.9f }, 0.0f }, { { 1713.9f, 137.0f, 1615.7f }, 0.0f },
        { { 1701.8f, 145.2f, 1628.6f }, 4.0f }, { { 1711.1f, 140.2f, 1610.9f }, 5.0f }, { { 1762.9f, 136.3f, 1602.5f }, 0.0f }, { { 1733.8f, 133.1f, 1587.1f }, 3.0f },
        { { 1697.1f, 142.0f, 1638.3f }, 0.0f }, { { 1696.0f, 141.1f, 1626.7f }, 0.0f }, { { 1697.2f, 138.9f, 1620.3f }, 0.0f }, { { 1712.4f, 137.6f, 1618.7f }, 0.0f },
        { { 1715.0f, 139.7f, 1642.2f }, 4.0f }, { { 1725.3f, 139.4f, 1609.4f }, 5.0f }, { { 1768.5f, 137.1f, 1597.3f }, 0.0f }, { { 1739.2f, 134.3f, 1604.4f }, 3.0f },
    };

    constexpr std::uint32_t WaveMs = 15000, PlayMs = WaveMs * WaveCount;
    constexpr std::uint32_t StaggerMs = 250, GrowMs = 300, GapMs = 700;    /* na elkaar verschijnen, groeien, en even niets voor de volgende golf */
    constexpr float SwingMs = 6000.0f;

    constexpr int WaveAt(std::uint32_t ms) { return ms < PlayMs ? static_cast<int>(ms / WaveMs) : -1; }
    constexpr int PointsOf(int target) { return Slots[target % SlotCount].m_Points; }

    /* Hoe groot het doel nu is : 0 weg, 1 helemaal. */
    constexpr float SizeAt(int target, std::uint32_t ms) {
        if (WaveAt(ms) != target / SlotCount)
            return 0.0f;
        const std::uint32_t in = ms % WaveMs, from = static_cast<std::uint32_t>(target % SlotCount) * StaggerMs, till = WaveMs - GapMs;
        if (in < from || in >= till)
            return 0.0f;
        const std::uint32_t age = in - from, left = till - in, edge = age < left ? age : left;
        return edge >= GrowMs ? 1.0f : static_cast<float>(edge + 1) / static_cast<float>(GrowMs + 1);
    }

    constexpr void PosAt(int target, std::uint32_t ms, float out[3]) {
        const Spot& s = Spots[target];
        const float side = s.m_Swing * std::sin(static_cast<float>(ms % WaveMs) / SwingMs * 6.2831853f + static_cast<float>(target));
        out[0] = s.m_Pos[0] + std::cos(StandYaw) * side;
        out[1] = s.m_Pos[1];
        out[2] = s.m_Pos[2] - std::sin(StandYaw) * side;
    }

    /* Een doel kijkt naar de schutters. */
    constexpr float YawOf(const float at[3]) { return std::atan2(Stand[0] - at[0], Stand[2] - at[2]); }

    /* Maten uit de natuurkunde van de echte doelen ; het grote bord is een vierkant op zijn punt. */
    constexpr float Radius[KindCount] = { 0.95f, 1.1f, 3.2f };
    /* Zoveel hoger dan zijn midden ligt het nulpunt van het model : het grote bord hangt aan een ophanging (doos in ActorInfo : 7,0 m
       omlaag, 6,4 m breed). */
    constexpr float Lift[KindCount] = { 0.0f, 0.0f, 3.83f };

    /*
     * Raakt het stuk van de baan van a naar b dit doel ? Geeft waar op het stuk (0 tot 1), of -1. De echte pijl vliegt per beeld 3 tot 4,5 m,
     * dus alleen het hele stuk telt, nooit de plek zelf.
     */
    constexpr float HitPart(int target, std::uint32_t ms, const float a[3], const float b[3]) {
        if (SizeAt(target, ms) <= 0.0f)
            return -1.0f;
        float at[3];
        PosAt(target, ms, at);
        const Kind kind = Slots[target % SlotCount].m_Kind;
        const float r = Radius[static_cast<int>(kind)];
        const float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, m[3] = { a[0] - at[0], a[1] - at[1], a[2] - at[2] };
        float t;
        if (kind == Kind::Balloon) {
            const float n = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            t = n < 1.0e-6f ? 0.0f : -(m[0] * d[0] + m[1] * d[1] + m[2] * d[2]) / n;
            t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
        } else {
            /* Een schijf : door het vlak heen, van voren of van achteren. */
            const float yaw = YawOf(at), nx = std::sin(yaw), nz = std::cos(yaw);
            const float s0 = m[0] * nx + m[2] * nz, s1 = s0 + d[0] * nx + d[2] * nz;
            if ((s0 > 0.0f) == (s1 > 0.0f))
                return -1.0f;
            t = s0 / (s0 - s1);
        }
        const float x = m[0] + d[0] * t, y = m[1] + d[1] * t, z = m[2] + d[2] * t;
        return x * x + y * y + z * z <= r * r ? t : -1.0f;
    }

    /*
     * Wie heeft welk doel. Raak : wij vragen het de server, en die zegt tegen iedereen wie het eerst was. Komt er geen antwoord (niemand
     * anders, of een server van voor deze minigame), dan telt hij voor ons ; komt het er later toch, dan geldt dat.
     */
    enum class Owner : std::uint8_t { Free, Asked, Mine, Other };
    constexpr std::uint64_t AskAgainMs = 700, GiveUpMs = 3000;

    class Board {
    public:
        constexpr void Clear() { *this = {}; }
        constexpr Owner Of(int target) const { return m_Target[target].m_Owner; }

        /* Vrij doel geraakt. alone : er is niemand om het aan te vragen. */
        constexpr bool Take(int target, bool alone, std::uint64_t now) {
            Target& t = m_Target[target];
            if (t.m_Owner != Owner::Free)
                return false;
            t = { alone ? Owner::Mine : Owner::Asked, now, now };
            return true;
        }

        /* De server zegt van wie hij is. true : er verandert iets. */
        constexpr bool Decide(int target, bool mine) {
            Target& t = m_Target[target];
            const Owner owner = mine ? Owner::Mine : Owner::Other;
            if (t.m_Owner == owner)
                return false;
            t.m_Owner = owner;
            return true;
        }

        /* Een doel om (opnieuw) naar te vragen, of -1. */
        constexpr int Ask(std::uint64_t now) {
            for (int i = 0; i < TargetCount; i++) {
                Target& t = m_Target[i];
                if (t.m_Owner != Owner::Asked)
                    continue;
                if (now - t.m_Since >= GiveUpMs)
                    t.m_Owner = Owner::Mine;
                else if (now - t.m_Asked >= AskAgainMs) {
                    t.m_Asked = now;
                    return i;
                }
            }
            return -1;
        }

        constexpr int Points() const {
            int n = 0;
            for (int i = 0; i < TargetCount; i++)
                n += m_Target[i].m_Owner == Owner::Mine ? PointsOf(i) : 0;
            return n;
        }

    private:
        struct Target { Owner m_Owner = Owner::Free; std::uint64_t m_Since = 0, m_Asked = 0; };
        Target m_Target[TargetCount];
    };

    /*
     *   MGHIT <spel> <partij> <ronde> <doel>
     * De server zet er het nummer van de eerste schutter voor en stuurt hem naar iedereen, ook naar de schutter ; vraagt een ander later
     * om hetzelfde doel, dan krijgt alleen die het antwoord.
     */
    struct Hit {
        std::uint32_t m_Run = 0;
        int m_Round = 0, m_Target = 0, m_From = 0;
    };

    inline int WriteHit(const char* game, const Hit& h, char* out, int cap) {
        const int n = std::snprintf(out, static_cast<std::size_t>(cap), "MGHIT %s %u %d %d\n", game, static_cast<unsigned>(h.m_Run), h.m_Round, h.m_Target);
        return n > 0 && n < cap ? n : 0;
    }

    inline bool ReadHit(const char* line, const char* game, Hit& h) {
        char name[24];
        unsigned run = 0;
        int end = 0;
        h = {};
        if (std::sscanf(line, "MGHIT %d %23s %u %d %d %n", &h.m_From, name, &run, &h.m_Round, &h.m_Target, &end) != 5 || line[end] != '\0')
            return false;
        h.m_Run = run;
        return std::strcmp(name, game) == 0 && h.m_From > 0 && run != 0 && h.m_Round >= 1 && h.m_Target >= 0 && h.m_Target < TargetCount;
    }

    /* Meeste punten bovenaan, wie stopte onderaan ; gelijke punten, gelijke plaats. */
    constexpr void RankPoints(minigame_rules::Line* lines, int n) {
        const auto ahead = [](const minigame_rules::Line& a, const minigame_rules::Line& b) {
            return a.m_Gone != b.m_Gone ? b.m_Gone : a.m_Gate > b.m_Gate;
        };
        for (int i = 1; i < n; i++)
            for (int k = i; k > 0 && ahead(lines[k], lines[k - 1]); k--) {
                const minigame_rules::Line t = lines[k];
                lines[k] = lines[k - 1];
                lines[k - 1] = t;
            }
        for (int i = 0; i < n; i++)
            lines[i].m_Place = !lines[i].m_Done || lines[i].m_Gone ? 0 : i > 0 && lines[i].m_Gate == lines[i - 1].m_Gate && lines[i - 1].m_Place > 0
                ? lines[i - 1].m_Place : i + 1;
    }

}
