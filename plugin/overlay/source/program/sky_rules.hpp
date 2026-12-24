#pragma once

#include <cstdint>

/*
 * Regels van het gedeelde weer, los van het spel (tools/test_sky_rules.cpp).
 *
 * Het spel dobbelt per klimaat drie dagen vooruit, zes weersoorten per dag (blokken van vier uur, het eerste om 4 uur).
 * Die tabel bewaart het in de save. Elke nieuwe dag schuift hij een dag op en komt er een dag achteraan.
 */
namespace coop::sky_rules {

    constexpr int Climates = 20, Days = 3, Slots = 6;
    constexpr int TableSize = Climates * Days * Slots;
    constexpr int LastType = 8; /* 0 helder, 1 bewolkt, 2 regen, 3 zware regen, 4 sneeuw, 5 zware sneeuw, 6 onweer, 7 onweer met regen, 8 zon met regen */

    struct Table {
        int          m_Day = -1; /* dagenteller van het spel ; -1 : geen tabel */
        std::uint8_t m_Types[TableSize] = {};

        constexpr bool Same(const Table& other) const {
            if (m_Day != other.m_Day)
                return false;
            for (int i = 0; i < TableSize; i++)
                if (m_Types[i] != other.m_Types[i])
                    return false;
            return true;
        }
    };

    /* Een cijfer per blok, zo staat het ook op de lijn. out : TableSize + 1 tekens. */
    constexpr void ToText(const Table& table, char* out) {
        for (int i = 0; i < TableSize; i++)
            out[i] = static_cast<char>('0' + table.m_Types[i]);
        out[TableSize] = '\0';
    }

    constexpr bool FromText(const char* text, Table& out) {
        for (int i = 0; i < TableSize; i++) {
            if (text[i] < '0' || text[i] > '0' + LastType)
                return false;
            out.m_Types[i] = static_cast<std::uint8_t>(text[i] - '0');
        }
        return text[TableSize] == '\0';
    }

    /* Het blok van nu (tijd 0..360, 15 per uur) : 4-8 uur is 0, 0-4 uur is 5. */
    constexpr int SlotOf(float time) {
        return time < 60.0f || time >= 360.0f ? 5 : static_cast<int>(time / 60.0f) - 1;
    }

    /* In de kou maakt het spel van regen sneeuw, van zware regen en onweer zware sneeuw. Dat hangt van hoogte en uur af en is
       hetzelfde weer. */
    constexpr bool Alike(int a, int b) {
        const auto cold = [](int rain, int snow) { return (rain == 2 && snow == 4) || ((rain == 3 || rain == 7) && snow == 5); };
        return a == b || cold(a, b) || cold(b, a);
    }

    /* Het weer volgen van wie dichtbij is. Staat de tabel gelijk, dan is er meestal niets te doen : bij een wissel loopt een
       klok hooguit een paar tellen voor, en dat verschil gaat vanzelf over. */
    class Follower {
    public:
        static constexpr int Patience = 180; /* beelden, ~6 s */

        /* wanted : zijn weer, actual : weer hier, own : soort uit onze tabel. Waar : dit weer aan het spel vragen. */
        constexpr bool Step(int wanted, int actual, int own, bool allowed) {
            if (!allowed || wanted < 0 || wanted > LastType) {
                *this = {};
                return false;
            }
            if (m_On && (wanted != m_Wanted || own != m_Own) && own == wanted)
                m_On = false; /* vanaf hier komt het vanzelf goed */
            m_Wanted = wanted;
            m_Own = own;
            if (m_On)
                return true;
            m_Differs = Alike(wanted, actual) ? 0 : m_Differs + 1;
            m_On = m_Differs > Patience;
            if (m_On)
                m_Differs = 0;
            return m_On;
        }

    private:
        bool m_On = false;
        int  m_Differs = 0, m_Wanted = -1, m_Own = -1;
    };

    /* Regen bij zonneschijn. Het spel dobbelt daar elk uur voor (6 tot 18 uur, helder weer, 5 op de 100) en laat het na het
       halve uur ophouden. Zelfde kansen, maar uit dag en uur : dan valt het bij iedereen in hetzelfde uur. */
    constexpr bool SunShower(int day, float time) {
        if (day < 0 || !(time >= 90.0f && time < 270.0f))
            return false;
        const int hour = static_cast<int>(time / 15.0f);
        std::uint32_t dice = static_cast<std::uint32_t>(day) * 24u + static_cast<std::uint32_t>(hour);
        dice = (dice ^ (dice >> 16)) * 0x45d9f3bu;
        dice = (dice ^ (dice >> 16)) * 0x45d9f3bu;
        dice ^= dice >> 16;
        const int minute = static_cast<int>((time - static_cast<float>(hour) * 15.0f) * 4.0f);
        return dice % 100u < 5u && minute < 31 + static_cast<int>(dice / 100u % 29u);
    }

}
