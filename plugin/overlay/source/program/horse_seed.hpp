#pragma once

#include <cstdint>

/*
 * Vast toeval voor paarden : zuivere regels, nagerekend door tools/test_horse_seed.cpp. Het spel dobbelt bij een punt voor wilde
 * paarden om het aantal, de soorten, de manen en de vacht. Hier komt dat uit de plek, dus bij alle spelers hetzelfde zonder iets te sturen.
 */
namespace coop::horse_seed {

    /* Soort, manen en vacht blijven zo lang gelijk, daarna staan er andere. Kort is mooier, maar rond de wissel kan wie er al stond nog
       de oude zien en wie dan aankomt de nieuwe. Een week in het spel is bijna 3 uur spelen. */
    inline constexpr int PeriodDays = 7;
    constexpr std::uint32_t Period(int day) { return day > 0 ? static_cast<std::uint32_t>(day / PeriodDays) : 0u; }

    /* Dag van de sessie. De server houdt de verste dag bij en stuurt die aan iedereen behalve aan wie zelf het verst is. */
    constexpr int SessionDay(int own, int session, bool fresh) { return fresh && session > own ? session : own; }

    constexpr std::uint32_t Mix(std::uint32_t h, std::uint32_t v) {
        h ^= v * 0xcc9e2d51u;
        h = (h ^ (h >> 16)) * 0x85ebca6bu;
        h = (h ^ (h >> 13)) * 0xc2b2ae35u;
        return h ^ (h >> 16);
    }

    /* Hele halve meters : een afrondingsverschil tussen twee pc's telt niet. De hoogte doet niet mee, die meet het spel. */
    constexpr std::uint32_t Cell(float v) { return static_cast<std::uint32_t>(static_cast<std::int32_t>(v * 2.0f + 32768.25f)); }
    constexpr std::uint32_t At(float x, float z) { return Mix(Mix(0x1f3a5c7bu, Cell(x)), Cell(z)); }

    /* Net als het toeval van het spel : 32 bits, dat neemt er zelf het deel van dat het nodig heeft (worp * keuzes >> 32). */
    constexpr std::uint32_t Count(float x, float z) { return Mix(At(x, z), 0x10u); }    /* staat vast : gekozen voor de dag bekend is */
    constexpr std::uint32_t KindOf(float x, float z, std::uint32_t period, std::uint32_t index) {
        return Mix(Mix(Mix(At(x, z), 0x20u), period), index);
    }
    constexpr std::uint32_t LookOf(float x, float z, std::uint32_t period) { return Mix(Mix(At(x, z), 0x30u), period); }

    constexpr bool Known(float x, float z) { return (x != 0.0f || z != 0.0f) && x > -15000.0f && x < 15000.0f && z > -15000.0f && z < 15000.0f; }

    /*
     * Welk paard van het groepje is dit ? Het spel zet nummer i op 5 m van het punt, op hoek i / aantal van de cirkel (main+0x788690 :
     * x met de sinus, z met de cosinus). Zo hangt het nummer niet af van welk paard het eerst klaar was met laden.
     */
    constexpr int SlotAt(float dx, float dz, int count) {
        constexpr float Turn3[][2] = { { 0.0f, 1.0f }, { 0.8660f, -0.5f }, { -0.8660f, -0.5f } };
        constexpr float Turn4[][2] = { { 0.0f, 1.0f }, { 1.0f, 0.0f }, { 0.0f, -1.0f }, { -1.0f, 0.0f } };
        if (count != 2 && count != 3 && count != 4)
            return 0;
        int best = 0;
        float bestDot = -1e30f;
        for (int i = 0; i < count; i++) {
            const float* const way = count == 3 ? Turn3[i] : Turn4[count == 2 ? i * 2 : i];
            if (const float dot = way[0] * dx + way[1] * dz; dot > bestDot) {
                bestDot = dot;
                best = i;
            }
        }
        return best;
    }

}
