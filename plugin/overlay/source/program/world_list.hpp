#pragma once

#include <cstdint>

/*
 * Wat er in de gezamenlijke wereld niet meer staat (HashId's) : omgehakte bomen (trees.cpp), kapotgemaakte voorwerpen
 * (vanish.cpp). De relay bewaart de lijst en geeft hem na elke lading opnieuw ; tot die er is geldt onze eigen kopie.
 * Open adressering, zodat elke acteur in elke ronde opgezocht kan worden. Alleen spelthread.
 */
namespace coop::world_list {

    class HashSet {
    public:
        static constexpr int MaxCount = 2048; /* zelfde grens als MAX_GONE in relay.py */

        bool Has(std::uint32_t hash) const { return hash != 0 && m_Slots[Find(hash)] == hash; }
        /* false : vol. */
        bool Add(std::uint32_t hash) {
            if (hash == 0)
                return false;
            const std::uint32_t at = Find(hash);
            if (m_Slots[at] == hash)
                return true;
            if (m_Count >= MaxCount)
                return false;
            m_Slots[at] = hash;
            m_Count++;
            return true;
        }
        void Clear() {
            for (std::uint32_t& slot : m_Slots)
                slot = 0;
            m_Count = 0;
        }
        int Count() const { return m_Count; }

    private:
        static constexpr std::uint32_t Size = 4096; /* macht van twee, hoogstens half vol : er is altijd een leeg vak */
        std::uint32_t Find(std::uint32_t hash) const {
            std::uint32_t at = (hash * 0x9E3779B1u) >> 20;
            while (m_Slots[at] != 0 && m_Slots[at] != hash)
                at = (at + 1) % Size;
            return at;
        }
        std::uint32_t m_Slots[Size] = {};
        int m_Count = 0;
    };

}
