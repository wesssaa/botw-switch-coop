#pragma once

#include <cstdint>

/*
 * Welk schild bij schildsurfen, zonder spelcode : los te testen (tools/test_minigame_shield.cpp).
 *
 * Het Dageraadschild (Radiant Shield) heeft van alle 33 schilden van 1.9.0 de laagste wrijving : SurfingFriction 0,1. Daarna komen het
 * Geavanceerd schild (038) met 0,15 en het Focus-schild (041) met 0,25 ; alle andere hebben 1,0.
 */
namespace coop::minigame_shield {

    constexpr const char Shield[] = "Weapon_Shield_036";
    /* Honderdsten, zoals het spel ze telt. Zelf heeft het 2600 ; dit is wat het Hyliaans schild van zichzelf heeft. */
    constexpr int Life = 80000;

    constexpr std::uint64_t BagMs = 3000;          /* zo lang mag het geven duren voor we het nog eens proberen */
    constexpr std::uint64_t SayMs = 6000;          /* na zoveel klaarstaan zeggen wat hij zelf kan doen */
    constexpr std::uint64_t LimitMs = 45000;       /* daarna wacht niemand meer op zijn schild */
    constexpr int MaxGiven = 2, MaxCleared = 2, MaxEquips = 6;

    /* Een schild dat voor iedereen gelijk is : zonder bonus (een ervan laat beter surfen) en nog lang niet stuk. */
    constexpr bool Ours(bool name, std::uint32_t bonus, int life) { return name && bonus == 0 && life >= Life / 2; }

    struct Look {
        bool m_Have = false;       /* ons schild zit in de tas */
        bool m_Held = false;       /* en hij heeft het om */
        bool m_Other = false;      /* hij heeft een ander schild om */
        bool m_Spare = false;      /* er is een ander schild om te pakken */
        bool m_Room = false;       /* er past er nog een bij */
        bool m_Guarded = false;    /* de gewone save ligt vast en is afgeschermd : pas dan aan de tas komen */
        bool m_Menu = false;       /* menu, gesprek of filmpje */
        bool m_Ground = false;     /* Link staat gewoon op de grond */
        std::uint64_t m_Waited = 0;
    };

    enum class Act : std::uint8_t {
        Wait,
        Ready,
        Clear,       /* een van zijn schilden even opzij */
        Give,
        Equip,       /* ons schild om */
        EquipOther,  /* ons schild lukt niet : dan zijn eigen */
        Late,        /* het duurt te lang : door zonder te wachten */
    };

    class Steps {
    public:
        constexpr Act Next(const Look& l, std::uint64_t now) {
            if (l.m_Held)
                return Act::Ready;
            if (!l.m_Guarded)
                return Act::Wait;
            if (l.m_Waited >= LimitMs)
                return Act::Late;
            if (l.m_Menu)
                return Act::Wait;
            if (l.m_Have) {
                if (!l.m_Ground || m_Equips >= MaxEquips)
                    return Act::Wait;
                m_Equips++;
                return Act::Equip;
            }
            if (m_Given > 0 && now - m_GivenAt < BagMs)
                return Act::Wait;
            if (l.m_Room && m_Given < MaxGiven) {
                m_Given++;
                m_GivenAt = now;
                return Act::Give;
            }
            if (!l.m_Room && m_Cleared < MaxCleared) {
                m_Cleared++;
                return Act::Clear;
            }
            if (l.m_Other)
                return Act::Ready;
            if (!l.m_Spare || !l.m_Ground || m_Others >= MaxEquips)
                return Act::Wait;
            m_Others++;
            return Act::EquipOther;
        }

        constexpr void Reset() { *this = Steps {}; }

    private:
        int m_Given = 0, m_Cleared = 0, m_Equips = 0, m_Others = 0;
        std::uint64_t m_GivenAt = 0;
    };

}
