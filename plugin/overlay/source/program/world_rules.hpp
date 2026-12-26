#pragma once

#include <cstdint>

/*
 * Hoort deze spelstand bij de wereld van de server ? (tools/relay.py, WRLD) Los van het spel, te testen met
 * tools/test_world_rules.cpp.
 */
namespace coop::world_rules {

    /* Hoe ver een spelstand is : torens, voltooide schrijnen en bevrijde Beesten, en alle vlaggen op 1. */
    struct Progress {
        int m_Real = 0;
        int m_Flags = 0;
    };

    constexpr int NewGameFlags = 20; /* zoveel vlaggen minder kan niet door spelen komen ; een nieuw spel begint met ongeveer 287 */

    /*
     * Het kenmerk hoort bij een spelstand die zo ver was (known), maar dit is minder : er is een nieuw spel begonnen zonder dat er
     * iets geladen is. Het kenmerk van de vorige spelstand geldt dan niet. Vlaggen gaan ook omlaag door een bloedmaan ; die komt
     * pas na het Grote Plateau, dus dan is er al een toren.
     */
    constexpr bool IsNewGame(const Progress& known, const Progress& now) {
        return known.m_Real > 0 ? now.m_Real == 0 : now.m_Real == 0 && now.m_Flags + NewGameFlags < known.m_Flags;
    }

    /* Antwoord van de server op onze WRLD (en op WRLA). */
    enum Status : int {
        Apart = 0,    /* niets delen */
        Open = 1,     /* hoort erbij */
        AskJoin = 2,  /* nieuwe spelstand, de wereld heeft al voortgang : overnemen ? */
        AskBring = 3, /* spelstand met voortgang van elders : toch meedoen ? (wat hij al had blijft van hem alleen) */
        AskLink = 4,  /* speelde hier al voor er kenmerken waren : hoort erbij ? */
        AskHost = 5,  /* wij zijn de host met een nieuwe spelstand : verder met de oude wereld ? nee : een nieuwe */
        AskStart = 6, /* wij zijn de host met oude voortgang en de server is leeg : hiermee beginnen ? */
    };

    /* 16 kleine hextekens, niet nul ; end : wat erna komt. */
    constexpr bool ReadId(const char* p, std::uint64_t& out, const char** end = nullptr) {
        std::uint64_t id = 0;
        for (int i = 0; i < 16; i++, p++) {
            if (*p >= '0' && *p <= '9')
                id = id << 4 | static_cast<std::uint64_t>(*p - '0');
            else if (*p >= 'a' && *p <= 'f')
                id = id << 4 | static_cast<std::uint64_t>(*p - 'a' + 10);
            else
                return false;
        }
        if (id == 0 || (*p != '\0' && *p != ' ' && *p != '\n'))
            return false;
        out = id;
        if (end != nullptr)
            *end = p;
        return true;
    }

}
