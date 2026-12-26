#pragma once

#include <cstdint>
#include <string_view>

/*
 * Zware vijanden : ieder zijn eigen, losse exemplaar. Zuivere regels, zonder het spel ; nagerekend door
 * tools/test_solo_rules.cpp. Het maakt niet uit met hoeveel spelers er gespeeld wordt.
 *
 * Sessie van 24-12-2026 : een gedeelde Lynel (Enemy_Lynel_Senior c8f83eea) wisselde telkens van leider en werd tot 71 m
 * teruggetrokken. De Lynel van een opdracht (fa64d5f6) had al een eigen AI per speler en was wel goed. Keuze van de
 * gebruiker : geen plek, animatie, doelwit of leiding delen ; ieder krijgt zijn eigen buit. De andere soorten hieronder
 * liepen langs dezelfde weg en kunnen dus hetzelfde krijgen.
 *
 * 25-12-2026, keuze van de gebruiker : vechten spelers er samen tegen, dan is alleen het leven gedeeld, als schade
 * (encounters.cpp, server : ENS en ENSD). Samen = allebei net nog geraakt en er dichtbij.
 */
namespace coop::solo_rules {

    constexpr bool IsLynel(const char* name) {
        return name != nullptr && std::string_view(name).starts_with("Enemy_Lynel_");
    }

    /* Namen uit ActorInfo.product.sbyml (1.9.0). */
    constexpr bool IsSolo(const char* name) {
        if (name == nullptr)
            return false;
        const std::string_view n(name);
        /* Lynel, Hinox en Stalnox, Molduga. */
        for (const std::string_view kind : { "Enemy_Lynel_", "Enemy_Giant_", "Enemy_Sandworm" })
            if (n.starts_with(kind))
                return true;
        /* Talus ; niet de kleintjes. */
        if (n.starts_with("Enemy_Golem_"))
            return !n.starts_with("Enemy_Golem_Little");
        /* Lopende Guardian ; niet het wrak dat op zijn plek blijft, de geschutskoepel (B) en de vliegende (C). */
        if (n.starts_with("Enemy_Guardian_A"))
            return n.find("_Fixed") == n.npos;
        /* Krachtproef in een schrijn ; niet de kleine wachters (Baby) en die in een Goddelijk Beest (_Dark). */
        if (n.starts_with("Enemy_Guardian_Mini_"))
            return n.find("_Baby") == n.npos && n.find("_Dark") == n.npos;
        return false;
    }

    /* Afstanden en tijden : keuzes, geen metingen. */
    inline constexpr float         KeepRadius = 100.0f;
    inline constexpr std::uint64_t FightUs = 20000000; /* zo lang na een klap vecht onze speler er nog mee */
    inline constexpr std::uint64_t NeverHit = ~0ull;

    /*
     * De partner versloeg de zijne en de vlag is hier binnen : mag de onze blijven staan ? Ja, zolang onze speler in de
     * buurt is of er net nog op sloeg. saved : een oude stand van de server (net geladen of later binnengekomen) ; dan
     * alleen midden in een gevecht. Zegt dit nee, dan haalt objects.cpp hem weg zoals elke verslagen vijand.
     */
    constexpr bool KeepOwn(float distance, std::uint64_t sinceHitUs, bool saved) {
        return sinceHitUs < FightUs || (!saved && distance <= KeepRadius);
    }

    /* Samen vechten. Blijven is ruimer dan beginnen, anders gaat het bij de grens telkens aan en uit. */
    inline constexpr float         JoinRadius = 60.0f, StayRadius = 80.0f;
    inline constexpr std::uint64_t JoinUs = 30000000, StayUs = 60000000;

    /*
     * Doet onze speler mee aan het gedeelde gevecht ? member : hij deed al mee. beaten : al verslagen, alleen hier nog niet
     * gevallen ; dan blijven, ook als een Molduga ver weg zwemt.
     */
    constexpr bool Fights(float distance, std::uint64_t sinceHitUs, bool member, bool beaten = false) {
        return (member && beaten) || (distance <= (member ? StayRadius : JoinRadius) && sinceHitUs < (member ? StayUs : JoinUs));
    }

    /*
     * Mag de laatste klap van een ander de onze verslaan ? Niet in de krachtproef : daar gaan een deur, een kist en vlaggen van
     * de schrijn aan de dood vast. Schade telt er wel samen, maar er blijft 1 over en ieder geeft zelf de laatste klap.
     */
    constexpr bool DiesTogether(const char* name) {
        return IsSolo(name) && !std::string_view(name).starts_with("Enemy_Guardian_Mini_");
    }

    /*
     * Wat er sinds de vorige ronde van de server kwam, in volgorde : schade (before), dan misschien een nieuw begin met leven
     * pool (0 = geen), dan weer schade (after). Nooit omhoog. joined : wij deden al mee ; onze eigen schade is dan al gemeld.
     * Komen wij er net bij en staat de onze lager dan pool, dan sloegen wij nog na onze melding : m_Report is die schade.
     */
    struct Shared {
        int m_Life = 0;
        int m_Report = 0;
    };

    constexpr Shared Share(int life, int before, int pool, int after, bool joined) {
        Shared s { life - before, 0 };
        if (pool > 0 && s.m_Life > pool)
            s.m_Life = pool;
        else if (pool > 0 && !joined)
            s.m_Report = pool - s.m_Life;
        s.m_Life -= after;
        if (s.m_Life < 0)
            s.m_Life = 0;
        return s;
    }

    /*
     * De Molduga zwemt onder het zand, waar niets hem kan raken. Daar niet laten sterven : wachten tot hij boven de laagste
     * hoogte van net uitkomt (sprong). low loopt mee met het duin, sneller dan hij een helling op zwemt. Is hij eruit, dan
     * blijft dat zo tot hij weer bijna op low is : ook verdoofd op het zand mag hij vallen. Keuzes, geen metingen.
     */
    struct Surface {
        float m_Low = 1.0e9f;
        bool m_Out = false;

        constexpr bool Out(float y, float seconds) {
            m_Low += (m_Out ? 0.25f : 5.0f) * seconds;
            if (y < m_Low)
                m_Low = y;
            m_Out = y - m_Low > (m_Out ? 1.0f : 2.0f);
            return m_Out;
        }
    };

    /*
     * Hij springt alleen op geluid. Staat iedereen stil, dan blijft hij onder het zand (proef 26-12-2026 : ruim 90 s). Daarom
     * niet eeuwig wachten. Zijn sterfanimatie haalt hem zelf naar boven (Sandworm.baiprog, "Die" : TargetSandOffset 2.0,
     * SandOffsetSpeed 0.3 ; zwemmen is -8 of -1). Tot die tijd staat hij op leven 1 : elke klap van Link is ook de laatste.
     */
    inline constexpr std::uint64_t BurrowWaitMs = 10000;

    constexpr bool MayFall(bool out, std::uint64_t waitedMs) {
        return out || waitedMs >= BurrowWaitMs;
    }

    /* Ligt hij na leven 0 zo lang nog in het spel, dan is het sterven blijven hangen : terug naar leven 1, voor een klap van Link. */
    inline constexpr std::uint64_t StuckDeadUs = 60000000;

    /* Een leven dat het spel zelf teruggaf is een nieuw begin, maar niet als hij al verslagen is : dan moet hij nog vallen. */
    constexpr bool Restarted(int life, int last, bool beaten) {
        return life > last && !beaten;
    }

    /*
     * Een Talus of Stalnox staat eerst op (uit de grond, uit losse botten). Of leven 0 daar tussenin goed afloopt, weten we niet :
     * de laatste klap van een ander wacht daarom tot wij er zo lang tegen vechten. Een keuze, geen meting.
     */
    inline constexpr std::uint64_t RiseMs = 8000;

    constexpr bool Risen(const char* name, std::uint64_t fightMs) {
        const std::string_view n(name);
        return fightMs >= RiseMs || !(n.starts_with("Enemy_Golem_") || n.starts_with("Enemy_Giant_Bone"));
    }

    constexpr bool Burrows(const char* name) {
        return name != nullptr && std::string_view(name).starts_with("Enemy_Sandworm");
    }

    /* Melding bij het begin, een keer per exemplaar. Alleen voor namen uit IsSolo, en Meester Kohga. */
    constexpr const char* TogetherText(const char* name, bool english) {
        const std::string_view n(name);
        if (IsLynel(name))
            return english ? "Fighting the Lynel together" : "Samen tegen de Lynel";
        if (n.starts_with("Enemy_Giant_Bone"))
            return english ? "Fighting the Stalnox together" : "Samen tegen de Stalnox";
        if (n.starts_with("Enemy_Giant_"))
            return english ? "Fighting the Hinox together" : "Samen tegen de Hinox";
        if (n.starts_with("Enemy_Golem_"))
            return english ? "Fighting the Talus together" : "Samen tegen de Talus";
        if (Burrows(name))
            return english ? "Fighting the Molduga together" : "Samen tegen de Molduga";
        if (n == "Enemy_Assassin_Senior")
            return english ? "Fighting Master Kohga together" : "Samen tegen Meester Kohga";
        return english ? "Fighting the Guardian together" : "Samen tegen de Guardian";
    }

}
