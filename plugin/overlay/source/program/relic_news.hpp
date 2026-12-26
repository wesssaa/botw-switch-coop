#pragma once

#include <cstdint>
#include <iterator>

/*
 * Verhaal van de vier Beesten naast elkaar (wens van de gebruiker, 25-12-2026). Ieder doet zijn eigen stappen (RelicSteps in
 * flags.cpp) ; hier alleen een korte melding als een ander een stap zet. Gewone C++, zodat tools/test_relic_news.cpp het test.
 * - Alleen een stap die net gebeurde (FLAG met een speler erbij), nooit uit het geheugen van de server. Elke stap een keer.
 * - Stappen vlak na elkaar : alleen de laatste van dat Beest. Komen er veel tegelijk, dan haalt de server iemands save in : stil.
 * - Hebben wij de stap al, dan is er niets te melden.
 * Water_Relic_Step2 en _Step3 staan er niet bij : Step2 kan terug naar 0 en gaat niet over het net, Step3 zet geen enkel gesprek.
 */
namespace coop::relic_news {

    constexpr std::uint32_t Hash(const char* s) {
        std::uint32_t c = 0xffffffffu;
        for (; *s != '\0'; s++) {
            c ^= static_cast<unsigned char>(*s);
            for (int i = 0; i < 8; i++)
                c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
        }
        return ~c;
    }

    struct Step {
        std::uint32_t m_Hash;
        int m_Beast;
        const char* m_Name;
        const char* m_Nl; /* komt achter de naam van de speler */
        const char* m_En;
    };

    /* Per Beest op volgorde van het verhaal. Een stap gaat aan als hij gedaan is. */
    constexpr Step Steps[] = {
        { Hash("Wind_Relic_Activated"), 0, "Wind_Relic_Activated", "begint aan Vah Medoh", "started Vah Medoh" },
        { Hash("Wind_Relic_Saki"), 0, "Wind_Relic_Saki", "zoekt Teba bij de vliegbasis", "is looking for Teba" },
        { Hash("Wind_Relic_Step1"), 0, "Wind_Relic_Step1", "heeft Teba gevonden", "found Teba" },
        { Hash("Wind_Relic_ParashawlFinished"), 0, "Wind_Relic_ParashawlFinished", "slaagde voor de vliegproef", "passed the flight test" },
        { Hash("Wind_Relic_BattleFinished"), 0, "Wind_Relic_BattleFinished", "schakelde Medohs kanonnen uit", "took out Medoh's cannons" },
        { Hash("Wind_Relic_Dungeon"), 0, "Wind_Relic_Dungeon", "heeft Vah Medoh bevrijd", "freed Vah Medoh" },
        { Hash("Wind_Relic_Finished"), 0, "Wind_Relic_Finished", "rondde Vah Medoh af", "finished Vah Medoh" },
        { Hash("Water_Relic_Activated"), 1, "Water_Relic_Activated", "begint aan Vah Ruta", "started Vah Ruta" },
        { Hash("Water_Relic_Step1"), 1, "Water_Relic_Step1", "sprak met Muzu", "talked to Muzu" },
        { Hash("Water_Relic_Step1_1"), 1, "Water_Relic_Step1_1", "gaat elektropijlen verzamelen", "is collecting shock arrows" },
        { Hash("Water_Relic_Step1_2"), 1, "Water_Relic_Step1_2", "heeft twintig elektropijlen", "has twenty shock arrows" },
        { Hash("Water_Relic_Step4"), 1, "Water_Relic_Step4", "heeft Vah Ruta gekalmeerd", "calmed Vah Ruta" },
        { Hash("Water_Relic_Step5"), 1, "Water_Relic_Step5", "heeft Vah Ruta bevrijd", "freed Vah Ruta" },
        { Hash("Water_Relic_Finished"), 1, "Water_Relic_Finished", "rondde Vah Ruta af", "finished Vah Ruta" },
        { Hash("Fire_Relic_Activated"), 2, "Fire_Relic_Activated", "begint aan Vah Rudania", "started Vah Rudania" },
        { Hash("Fire_Relic_NorthMine"), 2, "Fire_Relic_NorthMine", "zoekt Yunobo in de noordgroeve", "is looking for Yunobo" },
        { Hash("Fire_Relic_Storage"), 2, "Fire_Relic_Storage", "heeft Yunobo gevonden", "found Yunobo" },
        { Hash("Fire_Relic_GoGoronCity"), 2, "Fire_Relic_GoGoronCity", "sprak met Bludo", "talked to Bludo" },
        { Hash("Fire_Relic_GoDeathMt"), 2, "Fire_Relic_GoDeathMt", "hielp Yunobo bij de Eldin-brug", "helped Yunobo at the bridge" },
        { Hash("Fire_Relic_Bridge"), 2, "Fire_Relic_Bridge", "liet de Eldin-brug zakken", "lowered the Bridge of Eldin" },
        { Hash("Fire_Relic_BattlePlaying"), 2, "Fire_Relic_BattlePlaying", "joeg Rudania de krater in", "drove Rudania into the crater" },
        { Hash("Fire_Relic_Dungeon"), 2, "Fire_Relic_Dungeon", "heeft Vah Rudania bevrijd", "freed Vah Rudania" },
        { Hash("Fire_Relic_Finished"), 2, "Fire_Relic_Finished", "rondde Vah Rudania af", "finished Vah Rudania" },
        { Hash("Electric_Relic_Activated"), 3, "Electric_Relic_Activated", "begint aan Vah Naboris", "started Vah Naboris" },
        { Hash("Electric_Relic_Search"), 3, "Electric_Relic_Search", "zoekt de schuilplaats", "is looking for the hideout" },
        { Hash("Electric_Relic_Arrival"), 3, "Electric_Relic_Arrival", "is bij de schuilplaats", "reached the hideout" },
        { Hash("Electric_Relic_GetBack"), 3, "Electric_Relic_GetBack", "heeft de heilige schat terug", "got the heirloom back" },
        { Hash("Electric_Relic_Deliver"), 3, "Electric_Relic_Deliver", "is klaar voor Vah Naboris", "is ready for Vah Naboris" },
        { Hash("Electric_Relic_Strategy"), 3, "Electric_Relic_Strategy", "vecht tegen Vah Naboris", "is fighting Vah Naboris" },
        { Hash("Electric_Relic_Defeat"), 3, "Electric_Relic_Defeat", "heeft Vah Naboris bevrijd", "freed Vah Naboris" },
        { Hash("Electric_Relic_Finished"), 3, "Electric_Relic_Finished", "rondde Vah Naboris af", "finished Vah Naboris" },
    };
    constexpr int StepCount = static_cast<int>(std::size(Steps));
    static_assert(StepCount <= 32);

    constexpr int NameChars = 14; /* de banner houdt 46 tekens (notify::BannerChars) : naam, spatie, tekst van hoogstens 31 */

    struct Line {
        const Step* m_Step = nullptr;
        int m_From = 0;
        bool m_Ahead = false; /* wij missen ook de stap ervoor : hij is verder */
    };

    class News {
    public:
        static constexpr std::uint64_t GatherMs = 2000;
        static constexpr int MaxAtOnce = 3;

        /* have(vlag) : staat hij hier al (of is dat niet te lezen) ? */
        template <typename Have>
        constexpr void See(std::uint32_t hash, int from, std::uint64_t now, Have have) {
            for (int i = 0; i < StepCount; i++) {
                if (Steps[i].m_Hash != hash)
                    continue;
                if ((m_Told >> i & 1u) != 0)
                    return;
                m_Told |= 1u << i;
                if (have(hash))
                    return;
                const int b = Steps[i].m_Beast;
                m_Count++;
                m_LastMs = now;
                if (m_Wait[b].m_Step != nullptr && m_Wait[b].m_Step > &Steps[i])
                    return;
                m_Wait[b] = { &Steps[i], from, i > 0 && Steps[i - 1].m_Beast == b && !have(Steps[i - 1].m_Hash) };
                return;
            }
        }

        /* Volgende melding, als het even stil is. « Hij is verder » hoogstens een keer per Beest. */
        constexpr bool Next(std::uint64_t now, Line& out) {
            if (m_Count == 0 || now - m_LastMs < GatherMs)
                return false;
            for (int b = 0; b < 4 && m_Count <= MaxAtOnce; b++) {
                if (m_Wait[b].m_Step == nullptr)
                    continue;
                out = m_Wait[b];
                m_Wait[b] = {};
                if (out.m_Ahead && m_AheadTold[b])
                    out.m_Ahead = false;
                m_AheadTold[b] |= out.m_Ahead;
                return true;
            }
            for (Line& w : m_Wait)
                w = {};
            m_Count = 0;
            return false;
        }

    private:
        std::uint32_t m_Told = 0;
        int m_Count = 0;
        std::uint64_t m_LastMs = 0;
        Line m_Wait[4] {};
        bool m_AheadTold[4] {};
    };

}
