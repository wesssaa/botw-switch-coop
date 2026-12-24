#pragma once

#include <atomic>
#include <cstdint>

/*
 * Koroks die een speler al had voordat de partij opnieuw begon (tools/relay.py, KRST). Elke save zet ze een keer op nul en
 * krijgt dan het kenmerk van de lijst (bijlage van de spelstand, saves.cpp) ; vanaf dan zijn het gewone gedeelde Koroks. Het
 * kenmerk hoort bij de spelstand : wie een oudere spelstand laadt, begint daar opnieuw. Niets hiervan zonder KRST.
 * Kaartvoorwerpen uit een oude wereld (OLDF) gaan net zo, met een eigen lijst en een eigen kenmerk.
 */
namespace coop::korok_reset {

    constexpr int MaxFlags = 64; /* MAX_OLD_FLAGS van de relay ; past in een regel (net_probe.cpp, MaxLineLen) */

    struct List {
        std::uint32_t m_Tag = 0;      /* kenmerk ; 0 : geen lijst */
        bool m_Done = false;          /* bij deze speler staan ze al op nul : alleen het kenmerk overnemen */
        int m_Count = 0;
        std::uint32_t m_Flags[MaxFlags] = {};

        constexpr bool Has(std::uint32_t hash) const {
            for (int i = 0; m_Tag != 0 && i < m_Count; i++)
                if (m_Flags[i] == hash)
                    return true;
            return false;
        }
    };

    /* Een woord van precies 8 kleine hextekens ; schuift p door naar het volgende woord. */
    constexpr bool ReadHex8(const char*& p, std::uint32_t& out) {
        out = 0;
        for (int i = 0; i < 8; i++, p++) {
            const char c = *p;
            if (c >= '0' && c <= '9')
                out = out << 4 | static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f')
                out = out << 4 | static_cast<std::uint32_t>(c - 'a' + 10);
            else
                return false;
        }
        if (*p == ' ')
            return *++p != '\0';
        return *p == '\0';
    }

    /* Wat achter "KRST " of "OLDF " staat : <kenmerk> <0|1> <hash> ... Bij een fout blijft out leeg. */
    constexpr bool Parse(const char* p, List& out) {
        out = List {};
        List list;
        if (!ReadHex8(p, list.m_Tag) || list.m_Tag == 0 || (*p != '0' && *p != '1') || p[1] != ' ')
            return false;
        list.m_Done = *p == '1';
        for (p += 2; *p != '\0';) {
            if (list.m_Count >= MaxFlags || !ReadHex8(p, list.m_Flags[list.m_Count]) || list.m_Flags[list.m_Count] == 0)
                return false;
            list.m_Count++;
        }
        if (list.m_Count == 0)
            return false;
        out = list;
        return true;
    }

    /* Zaadjes die weg mogen : een per teruggezette Korok, maar de zaadjes van andere gevonden Koroks blijven. Al ingeruilde
       zaadjes blijven zoals ze zijn. */
    constexpr int SeedsToTake(int seeds, int reset, int otherFound) {
        const int spare = seeds - otherFound;
        return spare <= 0 ? 0 : spare < reset ? spare : reset;
    }

    /* Netwerkdraad schrijft, speldraad leest. */
    class Shared {
    public:
        void Store(const List& list) {
            m_Version.fetch_add(1, std::memory_order_acq_rel); /* oneven : bezig */
            m_Tag.store(list.m_Tag, std::memory_order_relaxed);
            m_Done.store(list.m_Done, std::memory_order_relaxed);
            m_Count.store(list.m_Count, std::memory_order_relaxed);
            for (int i = 0; i < MaxFlags; i++)
                m_Flags[i].store(list.m_Flags[i], std::memory_order_relaxed);
            m_Version.fetch_add(1, std::memory_order_release);
        }

        /* Onwaar : niets nieuws, of net bezig (dan bij de volgende keer). */
        bool Take(std::uint32_t& seen, List& out) const {
            const auto version = m_Version.load(std::memory_order_acquire);
            if (version == seen || (version & 1) != 0)
                return false;
            List list;
            list.m_Tag = m_Tag.load(std::memory_order_relaxed);
            list.m_Done = m_Done.load(std::memory_order_relaxed);
            list.m_Count = m_Count.load(std::memory_order_relaxed);
            for (int i = 0; i < MaxFlags; i++)
                list.m_Flags[i] = m_Flags[i].load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (m_Version.load(std::memory_order_relaxed) != version)
                return false;
            seen = version;
            out = list;
            return true;
        }

    private:
        std::atomic<std::uint32_t> m_Version { 0 };
        std::atomic<std::uint32_t> m_Tag { 0 };
        std::atomic<bool> m_Done { false };
        std::atomic<int> m_Count { 0 };
        std::atomic<std::uint32_t> m_Flags[MaxFlags] = {};
    };

    enum Kind { Koroks, Leftovers, KindCount };
    inline Shared g_List[KindCount];
    /* Kenmerk dat de spelstand van nu heeft (KRSD, OLFD), 0 : nog niet. Alleen de speldraad zet het. */
    inline std::atomic<std::uint32_t> g_Ready[KindCount] = {};

}
