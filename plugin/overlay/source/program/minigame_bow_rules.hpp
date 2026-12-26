#pragma once

#include "arrow_rules.hpp"

#include <cstdint>

/*
 * Welke boog bij boogschieten, en welk schot telt, zonder spelcode : los te testen (tools/test_minigame_bow.cpp).
 *
 * De Sheikah-boog (Royal Guard's Bow) schiet van alle bogen van 1.9.0 met gewone pijlen het hardst : ArrowFirstSpeed 8,0, waar alle andere
 * 4,5 of minder hebben. Dus ook het verst en het rechtst. Hij spant anderhalf keer zo vlug (ArrowChargeRate 1,5) en schiet een pijl per
 * schot. De Lichtboog en de Schemerboog (7,0) hebben eigen pijlen. Zijn enige nadeel, 20 schoten en dan stuk, halen wij weg met Life.
 */
namespace coop::minigame_bow {

    constexpr const char Bow[] = "Weapon_Bow_033", Arrow[] = "NormalArrow";
    constexpr int Life = 30000;                    /* honderdsten, zoals het spel ze telt : 300 schoten, in twee minuten niet op te krijgen */
    constexpr int ArrowsMin = 30, ArrowsFull = 100;

    constexpr std::uint64_t BagMs = 3000;          /* zo lang mag het geven duren voor we het nog eens proberen */
    constexpr std::uint64_t HandMs = 4000;         /* en zo lang het wisselen in zijn hand */
    constexpr std::uint64_t SayMs = 8000;          /* na zoveel klaarstaan zeggen wat hij zelf kan doen */
    constexpr std::uint64_t LimitMs = 45000;       /* daarna wacht niemand meer op zijn boog */
    constexpr std::uint64_t VolleyMs = 300;        /* de pijlen van een schot vertrekken binnen 160 ms van elkaar */
    constexpr int MaxGiven = 2, MaxCleared = 2, MaxEquips = 6;

    constexpr std::uint32_t SpreadFire = 0x10;     /* bonus "meer pijlen" (WeaponModifier::AddSpreadFire) */

    /* De boog die iedereen krijgt : zonder bonus, en nog lang niet stuk. */
    constexpr bool Ours(const char* name, std::uint32_t bonus, int life) { return arrow_rules::Same(name, Bow) && bonus == 0 && life >= Life / 2; }

    /* Schiet deze boog een gewone pijl per schot ? Alleen zo een mag als de onze niet lukt. */
    constexpr bool Single(const char* name, std::uint32_t bonus) {
        return name[0] != '\0' && !arrow_rules::Same(name, "Weapon_Bow_071") && !arrow_rules::Same(name, "Weapon_Bow_072")
            && arrow_rules::VolleyOf(name, (bonus & SpreadFire) != 0) == 1;
    }

    struct Look {
        bool m_Have = false;        /* onze boog zit in de tas */
        bool m_Worn = false;        /* de tas zegt dat hij hem draagt */
        bool m_InHand = false;      /* en Link draagt hem echt (de acteur), dat is niet hetzelfde */
        bool m_Arrows = false;      /* gewone pijlen, en die zijn uitgerust */
        bool m_Spare = false;       /* een eigen boog die een pijl per schot schiet */
        bool m_SpareWorn = false;   /* en die draagt hij echt */
        bool m_Room = false;        /* er past er nog een bij */
        bool m_Guarded = false;     /* de gewone save ligt vast en is afgeschermd : pas dan aan de tas komen */
        bool m_Menu = false;
        bool m_Ground = false;
        std::uint64_t m_Waited = 0;
    };

    enum class Act : std::uint8_t {
        Wait,
        Ready,
        Clear,       /* een van zijn bogen even opzij */
        Give,
        Equip,       /* onze boog en gewone pijlen */
        EquipOther,  /* onze boog lukt niet : een eigen, maar alleen een die een pijl per schot schiet */
        Late,        /* het duurt te lang : de anderen wachten niet meer. Een schot met een verkeerde boog telt dan nog steeds niet */
    };

    class Steps {
    public:
        constexpr Act Next(const Look& l, std::uint64_t now) {
            if (!l.m_Guarded)
                return Act::Wait;
            if (l.m_Worn && l.m_InHand && l.m_Arrows)
                return Act::Ready;
            if (l.m_Waited >= LimitMs)
                return Act::Late;
            if (l.m_Menu)
                return Act::Wait;
            if (l.m_Have) {
                /* Gevraagd : Link krijgt hem pas in handen als het spel hem gemaakt heeft. */
                if (!l.m_Ground || m_Equips >= MaxEquips || (l.m_Worn && l.m_Arrows && m_EquipAt != 0 && now - m_EquipAt < HandMs))
                    return Act::Wait;
                m_Equips++;
                m_EquipAt = now;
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
            if (l.m_SpareWorn && l.m_Arrows)
                return Act::Ready;
            if (!l.m_Spare || !l.m_Ground || m_Others >= MaxEquips || (m_EquipAt != 0 && now - m_EquipAt < HandMs))
                return Act::Wait;
            m_Others++;
            m_EquipAt = now;
            return Act::EquipOther;
        }

        constexpr void Reset() { *this = Steps {}; }

    private:
        int m_Given = 0, m_Cleared = 0, m_Equips = 0, m_Others = 0;
        std::uint64_t m_GivenAt = 0, m_EquipAt = 0;
    };

    /*
     * Onze schoten. Een pijl telt alleen als hij vertrok uit een boog die een pijl per schot schiet ; vertrekken er toch meer tegelijk, dan
     * telt er daarvan geen meer. Een schot is voorbij als er VolleyMs geen pijl meer bij kwam : dan pas weten we hoeveel het er waren.
     */
    class Shots {
    public:
        struct Shot {
            std::uint64_t m_At = 0;
            int m_Number = 0, m_Arrows = 0;
            bool m_Fair = false, m_Told = true;
        };

        /* Een pijl vertrekt. */
        constexpr void Leave(std::uint64_t at, bool fair) {
            Shot& last = m_Shots[(m_Count + Size - 1) % Size];
            if (last.m_Arrows > 0 && at - last.m_At < VolleyMs) {
                last.m_Arrows++;
                last.m_Fair = false;
                return;
            }
            m_Shots[m_Count % Size] = Shot { at, m_Count + 1, 1, fair, false };
            m_Count++;
        }

        /* Telt de pijl die toen vertrok ? */
        constexpr bool Fair(std::uint64_t at) const {
            for (const Shot& s : m_Shots)
                if (s.m_Arrows > 0 && at >= s.m_At && at - s.m_At < VolleyMs)
                    return s.m_Fair;
            return false;
        }

        /* Een schot dat voorbij is, een keer. */
        constexpr bool Tell(std::uint64_t now, Shot& out) {
            for (Shot& s : m_Shots)
                if (!s.m_Told && now >= s.m_At + VolleyMs) {
                    s.m_Told = true;
                    out = s;
                    return true;
                }
            return false;
        }

        constexpr int Count() const { return m_Count; }
        constexpr void Reset() { *this = Shots {}; }

    private:
        static constexpr int Size = 16;
        Shot m_Shots[Size] = {};
        int m_Count = 0;
    };

}
