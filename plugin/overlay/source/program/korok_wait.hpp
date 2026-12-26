#pragma once

#include <cstdint>

/*
 * De partner vond een Korok : wanneer komt het zaadje hier ? Zuivere regels, zonder het spel ; nagerekend door
 * tools/test_korok_wait.cpp.
 *
 * Staan wij bij dezelfde Korok, dan kan ons eigen filmpje net beginnen, en dat geeft zelf al een zaadje. Vlakbij blijft hij dus
 * van ons zolang wij er staan. Een blokpuzzel lossen allebei de spelen tegelijk op, ook als onze speler verder weg staat (gemeld
 * bij BOTW-COOP-PC : 11 m) : in die ruimere kring wachten we een poosje. Loopt er een gebeurtenis, dan wacht het zaadje al.
 */
namespace coop::korok_wait {

    inline constexpr float         Reach = 6.0f;
    inline constexpr float         FarReach = 40.0f;
    inline constexpr std::uint64_t FarMs = 15000;

    /* Onthoudt per Korok sinds wanneer het zaadje klaarligt. */
    class Waits {
    public:
        /* Nog even wachten ? distance : tot die Korok ; < 0 : hij is hier niet geladen. */
        constexpr bool Hold(std::uint32_t hash, float distance, std::uint64_t nowMs) {
            Item* item = nullptr;
            for (Item& i : m_Items)
                if (i.m_Hash == hash)
                    item = &i;
            if (distance < 0.0f || distance > FarReach) {
                if (item != nullptr)
                    *item = Item {};
                return false;
            }
            if (item == nullptr) {
                item = &m_Items[m_Next];
                m_Next = (m_Next + 1) % Max;
                *item = Item { hash, nowMs };
            }
            if (distance <= Reach || nowMs - item->m_SinceMs < FarMs)
                return true;
            *item = Item {};
            return false;
        }

    private:
        struct Item {
            std::uint32_t m_Hash = 0;
            std::uint64_t m_SinceMs = 0;
        };
        static constexpr int Max = 16;
        Item m_Items[Max] = {};
        int  m_Next = 0;
    };

}
