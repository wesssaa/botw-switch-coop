#pragma once

#include <cstdint>
#include <iterator>

#include "relic_news.hpp"

/*
 * Verhaal van de vier Beesten samen afvinken (besluit van de gebruiker, 28-12-2026). Gewone C++ ; tools/test_relic_steps.cpp test het.
 *
 * Tot V1.3 hield flags.cpp elke tussenstap tegen tot het Beest hier bevrijd was, want alleen de stapvlag overnemen zet het verhaal half :
 * het spel zet bij een stap ook vlaggen die niet gedeeld worden (wie meeloopt, kanonnen, brug, helm). Hier staan die erbij, zodat de
 * ander precies de stand krijgt die het spel zelf kent, nagelopen in de gebeurtenissen van 1.9.0 (Wind/Water/Fire/Electric_Relic,
 * Demo344, 346, 347, 348). Na een gevecht is dat de stand « opnieuw proberen » : Teba, Yunobo en Riju praten dan gewoon verder.
 *
 * Bewust niet los overgenomen (Alone) : Water_Relic_Step3. Die gaat aan midden in het gevecht op Sidons rug en hoort bij Step2, dat bij
 * opgeven weer teruggaat. Hij komt mee met Step4.
 */
namespace coop::relic_steps {

    using relic_news::Hash;

    struct Put {
        std::uint32_t m_Hash = 0;
        bool m_Value = false;
    };

    constexpr Put On(const char* name) { return { Hash(name), true }; }
    constexpr Put Off(const char* name) { return { Hash(name), false }; }

    constexpr int MaxPuts = 18;

    struct Row {
        std::uint32_t m_Step;
        int m_Beast;          /* 0 Wind, 1 Water, 2 Fire, 3 Electric : zoals BeastGates in flags.cpp */
        bool m_Location;      /* het Beest staat hierna klaar om in te gaan : reispunt op de kaart (Location_Remains...) */
        bool m_Ends;          /* beeindigt ook een eigen tocht die nog loopt (m_Puts zet die netjes uit) */
        Put m_Puts[MaxPuts];  /* m_Hash 0 : einde */
    };

    /* Per Beest op volgorde van de quest (Quest/QuestProduct.sbquestpack). */
    constexpr Row Rows[] = {
        { Hash("Wind_Relic_Saki"), 0, false, false, {} },
        { Hash("Wind_Relic_Step1"), 0, false, false, { On("Wind_Relic_NPC010_First"), On("IsPlayed_Demo174_0") } },
        { Hash("Wind_Relic_ParashawlFinished"), 0, false, false, { On("Wind_Relic_Parashawl"), On("Wind_Relic_ParashawlPlaying"),
            On("Wind_Relic_ParashawlSucceeded"), On("Wind_Relic_ParashawlFailed"), On("Wind_Relic_ParashawlClear") } },
        { Hash("Wind_Relic_BattleFinished"), 0, true, false, { On("Wind_Relic_Battle"), On("Wind_Relic_BattlePlaying"),
            On("Wind_Relic_BattleSucceeded"), On("Wind_Relic_BattleEscape"), On("Wind_Relic_BattleClear"),
            On("Wind_Relic_Battery_A_02_Die_Front"), On("Wind_Relic_Battery_A_02_Die_Rear"), On("Wind_Relic_Battery_A_02_Die_R"),
            On("Wind_Relic_Battery_A_02_Die_L"), On("Wind_Relic_WindRelicONOFF"), Off("Wind_Relic_BattleStart"),
            Off("Wind_Relic_BatteryONOFF"), Off("Wind_Relic_Sky") } },

        { Hash("Water_Relic_Step1"), 1, false, false, {} },
        { Hash("Water_Relic_Step1_1"), 1, false, false, { On("RinelSearch_Ready"), Off("Water_Relic_BoysNotRun") } },
        { Hash("Water_Relic_Step1_2"), 1, false, false, { On("RinelSearch_Ready"), Off("Water_Relic_BoysNotRun") } },
        { Hash("Water_Relic_Step4"), 1, true, false, { On("Water_Relic_Step2"), On("Water_Relic_Step3"), On("Water_Relic_RainStop"),
            On("IsPlayed_Demo120_0") } },

        { Hash("Fire_Relic_NorthMine"), 2, false, false, {} },
        { Hash("Fire_Relic_Storage"), 2, false, false, { On("Fire_Relic_Meet_StrageYunBo"), On("IsPlayed_Demo346_0"),
            On("IsPlayed_Demo175_0"), On("IsPlayed_Demo346_1") } },
        { Hash("Fire_Relic_GoGoronCity"), 2, false, false, {} },
        { Hash("Fire_Relic_GoDeathMt"), 2, false, false, { On("Fire_Relic_GoDeathMt_Enemy"), On("Fire_Relic_GoDeathMt_EnemyDie"),
            On("Fire_Relic_Bridge_Enemy_A_Die"), On("Fire_Relic_Bridge_Enemy_B_Die"), On("Fire_Relic_Bridge_Cannon") } },
        { Hash("Fire_Relic_Bridge"), 2, false, false, { On("Fire_Relic_DeathBridgeONOFF"), On("Fire_Relic_DemoArea_Demo346_4"),
            Off("Fire_Relic_Bridge_Cannon") } },
        /* Derde kanon. Zelfde vlaggen als Demo346_4 en Demo346_6 ; het opruimen van de tocht met Yunobo staat in EscortEnds. */
        { Hash("Fire_Relic_BattlePlaying"), 2, true, true, { On("Fire_Relic_Battle"), On("Fire_Relic_Demo346_4_1st"), On("Fire_Relic_Demo346_4"),
            On("Fire_Relic_DeathMt_Wind_OFF"), On("Fire_Relic_FireRelicONOFF"), On("Fire_Relic_Battle1stAttack"),
            On("Fire_Relic_Battle2ndAttack"), On("Fire_Relic_Battle3rdAttack"), On("Fire_Relic_StopForever_VolcanicPlume"),
            On("IsPlayed_Demo114_0"), Off("Fire_Relic_DeathMT_Cannon1"), Off("Fire_Relic_DeathMT_Cannon2"),
            Off("Fire_Relic_DeathMT_Cannon3"), Off("Fire_Relic_DroneONOFF_Demo346_4") } },

        { Hash("Electric_Relic_Search"), 3, false, false, {} },
        { Hash("Electric_Relic_Arrival"), 3, false, false, {} },
        { Hash("Electric_Relic_GetBack"), 3, false, false, { On("RemainsElectric_2nd") } },
        { Hash("Electric_Relic_Deliver"), 3, false, false, { On("Electlic_Relic_raimeinokabuto"), On("Demo347_2RougeGenFlg") } },
        /* De ander begint aan het gevecht. Riju staat bij de uitkijkpost en vraagt of je (weer) wilt, zoals na een verloren gevecht. */
        { Hash("Electric_Relic_Strategy"), 3, false, false, { On("Electlic_Relic_Rush"), On("Electlic_Relic_Sunazarashi"),
            On("Electric_Relic_SunazarashiRouge"), Off("Demo347_2RougeGenFlg") } },
        { Hash("Electric_Relic_Invasion"), 3, true, false, { On("IsPlayed_Demo123_0"), Off("Electric_Relic_SunazarashiRouge") } },
    };
    constexpr int RowCount = static_cast<int>(std::size(Rows));
    static_assert(RowCount <= 32);

    /* Gedeelde stappen die nooit los overgenomen worden (zie boven). */
    constexpr std::uint32_t Alone[] = { Hash("Water_Relic_Step3") };

    /* Loopt er hier zelf een tocht, gevecht of proef van dit Beest, dan wacht de stap van de ander. */
    constexpr std::uint32_t Busy[4][5] = {
        { Hash("ParasailStaminaRecover"), Hash("Wind_Relic_Parashawl_Fail_AreaInAppear"), Hash("Wind_Relic_BattleStart"),
          Hash("Wind_Relic_Sky"), Hash("SaveProhibition") },
        { Hash("Water_Relic_PlayerInBattleArea"), Hash("Demo_Test01"), Hash("WarpProhibition"), Hash("SaveProhibition") },
        { Hash("Fire_Relic_NPC020_Follow"), Hash("Fire_Relic_Bridge_AreaInAppear"), Hash("Fire_Relic_BattlePlaying_AreaInAppear") },
        { Hash("Electric_Relic_Battle"), Hash("Electlic_Relic_Demo347_2"), Hash("WarpProhibition"), Hash("SaveProhibition") },
    };

    /* Yunobo loopt hier nog mee terwijl de ander het derde kanon afvuurde : dan komt hij niet meer verder (IsPlayed_Demo114_0 haalt
       Yunobo en Rudania van de berg). Zelfde vlaggen uit als het einde van Demo346_6_Cannon03, anders blijft reizen verboden. */
    constexpr std::uint32_t EscortEnds[] = {
        Hash("PlayerUpdateOnlyBottomComebackPos"), Hash("Fire_Relic_BattlePlaying_ForceSavePos_YunBo_Bridge00"),
        Hash("Fire_Relic_BattlePlaying_ForceSavePos_YunBo_Cannon1st"), Hash("Fire_Relic_BattlePlaying_ForceSavePos_YunBo_Cannon2nd"),
        Hash("Fire_Relic_BattlePlaying_ForceSavePos_YunBo_Cannon3nd"), Hash("Fire_Relic_NPC020_Follow"), Hash("Fire_Relic_YunboStopGo"),
        Hash("Fire_Relic_Bridge_AreaInAppear"), Hash("Fire_Relic_Bridge_AreaIn"), Hash("Fire_Relic_BattlePlaying_AreaInAppear"),
        Hash("Fire_Relic_BattlePlaying_AreaIn"), Hash("WarpProhibition"), Hash("KillTimeProhibition"),
    };

    constexpr int RowOf(std::uint32_t hash) {
        for (int i = 0; i < RowCount; i++)
            if (Rows[i].m_Step == hash)
                return i;
        return -1;
    }

    constexpr bool IsAlone(std::uint32_t hash) {
        for (const std::uint32_t a : Alone)
            if (a == hash)
                return true;
        return false;
    }

    /* Laatste stap voor het Beest zelf. */
    constexpr int LastRow(int beast) {
        int last = -1;
        for (int i = 0; i < RowCount; i++)
            if (Rows[i].m_Beast == beast)
                last = i;
        return last;
    }

    /* Verste stap die de ander heeft en wij niet ; -1 : niets te doen. wanted : bit per rij, is(hash, waarde). */
    template <typename Is>
    constexpr int Target(std::uint32_t wanted, int beast, Is is) {
        int target = -1;
        for (int i = 0; i < RowCount; i++)
            if (Rows[i].m_Beast == beast && (wanted >> i & 1u) != 0 && is(Rows[i].m_Step, false))
                target = i;
        return target;
    }

    template <typename Is>
    constexpr bool IsBusy(int beast, Is is) {
        for (const std::uint32_t b : Busy[beast])
            if (b != 0 && is(b, true))
                return true;
        return false;
    }

    enum class Go { Now, EndEscort, Wait };

    template <typename Is>
    constexpr Go MayApply(int row, Is is) {
        return !IsBusy(Rows[row].m_Beast, is) ? Go::Now : Rows[row].m_Ends ? Go::EndEscort : Go::Wait;
    }

    /* Alles wat bij rij target hoort en hier nog niet zo staat : eerst de rijen die hier al gedaan zijn overslaan, dan van elke gemiste
       rij de vlaggen (een latere rij wint) en als laatste de stappen zelf. put(hash, waarde, isStap). */
    template <typename Is, typename Do>
    constexpr void Apply(int target, Is is, Do put) {
        std::uint32_t missed = 0;
        for (int i = 0; i <= target; i++)
            if (Rows[i].m_Beast == Rows[target].m_Beast && is(Rows[i].m_Step, false))
                missed |= 1u << i;
        const auto later = [&](int row, std::uint32_t hash) {
            for (int j = row + 1; j <= target; j++)
                if ((missed >> j & 1u) != 0)
                    for (const Put& p : Rows[j].m_Puts)
                        if (p.m_Hash == hash)
                            return true;
            return false;
        };
        for (int i = 0; i <= target; i++)
            if ((missed >> i & 1u) != 0)
                for (const Put& p : Rows[i].m_Puts)
                    if (p.m_Hash != 0 && !later(i, p.m_Hash) && is(p.m_Hash, !p.m_Value))
                        put(p.m_Hash, p.m_Value, false);
        for (int i = 0; i <= target; i++)
            if ((missed >> i & 1u) != 0)
                put(Rows[i].m_Step, true, true);
    }

}
