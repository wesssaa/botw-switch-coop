#pragma once

/*
 * Regels van de gedeelde bloedmaan, los van het spel (tools/test_moon_rules.cpp).
 *
 * Het spel doet er twee middernachten over : bij de eerste wordt de timer 0 en de dag rood (vlag WM_BloodyDay), bij de tweede
 * speelt Demo011_0 en wist gdt::Manager alle vlaggen met ResetOnBloodMoon. Slapen over die nacht heen wist ook.
 */
namespace coop::moon_rules {

    constexpr float TimerSlack = 20.0f; /* zoveel mag de timer hier hoger staan dan die van de sessie */
    constexpr int   CalmFrames = 60;    /* ~2 s rust voor een stille wisbeurt midden in de wereld */
    constexpr int   DeafFrames = 150;   /* net klaar : een opdracht die nog onderweg was niet nog eens uitvoeren */
    constexpr int   SettleMax = 900;    /* beelden : zo lang wachten tot timer en rode dag goed staan */

    /* Welke wisbeurt was dit ? */
    enum class Wipe : int {
        Unknown, /* geen bloedmaan (het spel gebruikt dezelfde weg ook bij opnieuw proberen) */
        Real,    /* de echte bloedmaan van deze wereld */
        CatchUp, /* wij liepen achter op de sessie */
    };

    /* Onthoudt de laatste rode dag. De nacht erna hoort bij de bloedmaan ; op de rode dag zelf is een wisbeurt iets anders. */
    class RedDay {
    public:
        /* fading : het spel zet de vlag zo uit (150 beelden na middernacht), dit is geen nieuwe rode dag. */
        constexpr void See(bool red, bool fading, int day) {
            if (red && !fading)
                m_Day = day;
            else if (day < m_Day) /* oudere save geladen */
                m_Day = -1;
        }
        constexpr bool Passed(int day) const { return m_Day >= 0 && day == m_Day + 1; }
        constexpr void Done() { m_Day = -1; } /* een rode dag geeft een bloedmaan */

    private:
        int m_Day = -1;
    };

    constexpr Wipe Judge(bool behind, bool redPassed) {
        return behind ? Wipe::CatchUp : redPassed ? Wipe::Real : Wipe::Unknown;
    }

    /* Na het wissen : staan de vlaggen er nog, dan laadde de speler intussen een andere stand en is het werk niet gedaan. */
    constexpr bool Stuck(int before, int after) { return before >= 6 && after * 2 > before; }

    /* Mag deze wereld een rode dag overnemen ? Alleen op dezelfde dag, en niet op het plateau : daar geeft het spel geen bloedmaan. */
    constexpr bool MayTurnRed(bool red, bool fading, int day, int sessionDay, int leftPlateau) {
        return !red && !fading && day == sessionDay && leftPlateau == 1;
    }

}
