#pragma once

#include <bit>
#include <cstdint>

/*
 * Kaartspelden van de partner herkennen. Het spel heeft een speld per kleur en bewaart die in de save ; van wie hij is staat er
 * niet bij. Een speld die wij voor de partner zetten krijgt daarom een merk : de laagste 6 bits van elke coordinaat (hoogstens
 * 6 cm verschuiving). Zo is hij ook na laden te herkennen. Een eigen speld heeft dat merk bij toeval 1 op de 52000 keer.
 * In het merk van de hoogte zit ook het nummer van de speler die hem zette (P1..P4 ; 0 = onbekend, zoals voor V1.1).
 */
namespace coop::pin_rules {

    constexpr std::uint32_t MarkMask = 0x3f;
    constexpr std::uint32_t MarkBits = 0x2a;

    constexpr int MaxOwner = 4;

    constexpr float Mark(float v, int owner = 0) {
        const auto bits = MarkBits + static_cast<std::uint32_t>(owner > 0 && owner <= MaxOwner ? owner : 0);
        return std::bit_cast<float>((std::bit_cast<std::uint32_t>(v) & ~MarkMask) | bits);
    }

    constexpr int Low(float v) { return static_cast<int>(std::bit_cast<std::uint32_t>(v) & MarkMask) - static_cast<int>(MarkBits); }

    /* Nummer van de speler die hem zette, 0 = een ander maar onbekend wie, -1 = onze eigen speld. */
    constexpr int Owner(const float pos[3]) {
        const int owner = Low(pos[1]);
        return Low(pos[0]) == 0 && Low(pos[2]) == 0 && owner >= 0 && owner <= MaxOwner ? owner : -1;
    }

    constexpr bool IsMarked(const float pos[3]) { return Owner(pos) >= 0; }

}
