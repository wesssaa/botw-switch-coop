#pragma once

#include "pvp_geom.hpp"

#include <cstdint>
#include <cstring>

/*
 * Elkaar raken : wanneer en waar raakt een slag ? De beelden komen uit de reeksen van Link zelf (GameROMPlayer 1.9.0, Player_Cut*.bas,
 * HoldEvent 3 = "aanval aan"), de hoeken uit de baan van het wapenbot in die beelden (Player_Animation.sbfres). 30 beelden per seconde.
 * Hoek : 0 = recht vooruit, plus = links van Link, min = rechts. Zonder afhankelijkheden : tools/test_pvp_swings.cpp.
 */
namespace coop::pvp::swings {

    /* Codes van anim_state (Actions) ; pvp.cpp controleert dat ze kloppen. */
    enum Code : std::uint8_t {
        CutS1 = 1, CutS2 = 2, CutS3 = 3, CutSF = 4, CutDash = 5, CutFall = 6, CutJump = 7,
        CutCharge = 18, CutChargeF = 19, LswordSpin = 20, CutRush = 21, CutRushFinish = 22, CutAfterJust = 23, CutS4 = 24, CutNinja = 25,
        CutAfterJump = 27, RideCut = 28, RideCutJump = 29, CutJumpLand = 93, CutFallLand = 94, RideCutLeft = 191,
    };

    constexpr bool IsLand(std::uint8_t c) { return c == CutJumpLand || c == CutFallLand; }
    constexpr bool IsAir(std::uint8_t c) { return c == CutFall || c == CutJump || c == RideCutJump; }
    constexpr bool IsRide(std::uint8_t c) { return c == RideCut || c == RideCutLeft; }
    constexpr bool IsSpin(std::uint8_t c) { return c == CutSF || c == CutCharge || c == CutChargeF || c == LswordSpin; }
    /* Niet : 26 CutReverse (het wapen ketst af), pakken en wegbergen (75, 76) en gooien (58 : het wapen zelf wordt gevolgd). */
    constexpr bool IsCut(std::uint8_t c) {
        return (c >= CutS1 && c <= CutJump) || (c >= CutCharge && c <= CutNinja) || c == CutAfterJump || c == RideCutJump || IsRide(c) || IsLand(c);
    }

    constexpr int Open = -1;   /* tot de landing, of tot hij ophoudt met draaien */

    struct Swing {
        int m_From = 0, m_To = 0;               /* eerste en laatste beeld waarin het wapen raakt */
        geom::Arc m_Arc;
        int m_From2 = 0, m_To2 = 0;             /* tweede stuk (uitgeput : later) ; 0 = geen */
    };

    /* kind : 'p' speer, 'l' tweehandig, anders zwaard of knuppel. */
    constexpr Swing Of(std::uint8_t code, char kind) {
        const bool p = kind == 'p', l = kind == 'l';
        constexpr geom::Arc Stab { -8, 8 }, Chop { -50, 45 }, Round { -180, 180 };
        switch (code) {
            case CutS1: return l ? Swing { 16, 21, { -65, 55 } } : p ? Swing { 0, 2, Stab } : Swing { 0, 4, { -85, 70 } };
            case CutS2: return l ? Swing { 16, 21, { -65, 65 } } : p ? Swing { 0, 2, Stab } : Swing { 0, 4, { -95, 80 } };
            case CutS3:
            case CutS4: return l ? Swing { 16, 21, { -65, 65 } } : p ? Swing { 0, 2, Stab } : Swing { 0, 4, { -90, 70 } };
            case CutSF: return l ? Swing { 11, 17, { -80, 66 } } : p ? Swing { 6, 9, Stab } : Swing { 9, 16, { -95, 56 } };
            case CutDash: return l ? Swing { 3, 12, { -40, 15 } } : p ? Swing { 3, 12, Stab } : Swing { 2, 8, { -43, 20 } };
            /* In de lucht : tot hij landt. Bij een sprong gaat het wapen eerst omhoog. */
            case CutFall: return Swing { 2, Open, { -45, 45, -2.6f, 1.2f } };
            case CutJump: return Swing { l ? 10 : 15, Open, { -45, 45, -2.6f, 1.6f } };
            case RideCutJump: return Swing { p ? 8 : l ? 6 : 15, Open, { -45, 45, -2.8f, 1.6f } };
            case CutJumpLand: return Swing { 0, l ? 3 : 6, { -25, 25, -1.8f, 1.6f } };
            case CutFallLand: return Swing { 0, 3, { -60, 60, -1.8f, 1.6f } };
            case CutCharge: return l ? Swing { 5, 15, { -100, 52 }, 32, 37 } : p ? Swing { 0, 2, Stab } : Swing { 1, 25, Round };
            case CutChargeF: return p ? Swing { 6, 12, Stab, 21, 24 } : Swing { 1, 14, Round };
            case LswordSpin: return Swing { 38, Open, Round };
            case CutRush: return l ? Swing { 12, 21, { -90, 60 } } : p ? Swing { 0, 2, Stab } : Swing { 2, 13, { -110, 100 } };
            case CutRushFinish: return l ? Swing { 22, 28, Chop } : p ? Swing { 4, 10, Stab } : Swing { 9, 13, { -95, 56 } };
            case CutAfterJust: return l ? Swing { 9, 15, { -90, 60 } } : p ? Swing { 7, 13, Stab } : Swing { 7, 10, { -80, 25 } };
            case CutNinja: return Swing { 19, 24, Chop };
            case CutAfterJump: return l ? Swing { 22, 25, { -50, 15 } } : p ? Swing { 20, 23, Stab } : Swing { 20, 25, { -50, 45 } };
            /* In het zadel : alleen aan de kant van de slag, en naar beneden tot iemand op de grond. */
            case RideCut: return Swing { 1, l ? 14 : p ? 6 : 8, { p ? -130.0f : -165.0f, -25, -2.8f, 1.8f } };
            case RideCutLeft: return Swing { 1, l ? 14 : p ? 6 : 8, { 25, p ? 130.0f : 165.0f, -2.8f, 1.8f } };
            default: return {};
        }
    }

    /* Bereik van het midden van Link tot het lichaam van de ander (daar komt zijn straal nog bij). De punt van het wapen komt in de
       reeksen tot 2,1 m (zwaard), 2,5 m (tweehandig) en 3,1 m (speer) ; een beetje ruimte voor de vertraging van de verbinding. */
    constexpr float Reach(char kind) { return kind == 'p' ? 3.3f : kind == 'l' ? 3.0f : 2.5f; }

    enum class Phase : std::uint8_t { Before, Hits, Between, Over };

    /* checked : er is al een beeld in dit stuk nagekeken. Bij haperend beeld telt een stuk altijd minstens een keer mee. */
    constexpr std::uint64_t SlackMs = 70, OpenMaxMs = 4000;
    constexpr std::uint64_t FrameMs(int frame) { return static_cast<std::uint64_t>(frame) * 1000 / 30; }

    constexpr Phase PhaseAt(const Swing& s, std::uint64_t ms, bool checked) {
        if (ms < FrameMs(s.m_From))
            return Phase::Before;
        if (s.m_To == Open)
            return ms < OpenMaxMs ? Phase::Hits : Phase::Over;
        if (ms <= FrameMs(s.m_To) + SlackMs || !checked)
            return Phase::Hits;
        if (s.m_To2 == 0 || ms > FrameMs(s.m_To2) + SlackMs)
            return Phase::Over;
        return ms < FrameMs(s.m_From2) ? Phase::Between : Phase::Hits;
    }

    /* Zwaarte van de reactie : 0 wankelt licht, 1 middel, 2 gaat neer. Derde slag, sprint- en draaiaanval middel ; van boven en het
       einde van een flurry rush : neer. Een tweehandig wapen een stap meer. */
    constexpr int Level(std::uint8_t code, char kind) {
        const int level = IsAir(code) || IsLand(code) || code == CutAfterJump || code == CutRushFinish ? 2 : code >= CutS3 ? 1 : 0;
        return kind == 'l' && level < 2 ? level + 1 : level;
    }

    constexpr bool Strong(std::uint8_t code) { return IsSpin(code) || code == CutRush || code == CutRushFinish; }

    /* ---- vuur, ijs en stroom ---- */
    enum Element : std::int32_t { NoElement = 0, Fire = 1, Ice = 2, Shock = 3, Wind = 4, ElementCount };

    /* _033 vuur, _034 ijs, _035 stroom : van elke soort wapen (bchemical van 1.9.0). Een staf raakt alleen met de stok. */
    constexpr Element ElementOf(const char* name) {
        if (name == nullptr)
            return NoElement;
        const auto is = [name](const char* prefix, char last) {
            int i = 0;
            for (; prefix[i] != '\0'; i++)
                if (name[i] != prefix[i])
                    return false;
            return name[i] == '0' && name[i + 1] == '3' && name[i + 2] == last && name[i + 3] == '\0';
        };
        for (const char* prefix : { "Weapon_Sword_", "Weapon_Lsword_", "Weapon_Spear_" })
            for (char last = '3'; last <= '5'; last++)
                if (is(prefix, last))
                    return static_cast<Element>(last - '2');
        return NoElement;
    }

    /* Lading van zo'n wapen (ChemicalEnergy*) : 4 klappen, een speer 5 ; na 60 beelden rust komt er elke 25 beelden een terug. */
    struct Charge {
        int m_Used = 0;
        std::uint64_t m_LastMs = 0;

        constexpr bool Take(char kind, std::uint64_t now) {
            const std::uint64_t rest = now - m_LastMs;
            const int back = m_LastMs == 0 || rest < 2000 ? 0 : static_cast<int>((rest - 2000) / 833);
            m_Used = m_Used > back ? m_Used - back : 0;
            if (m_Used >= (kind == 'p' ? 5 : 4))
                return false;
            m_LastMs = now;
            m_Used++;
            return true;
        }
    };

    /*
     * Korokblad : de slag zelf doet bijna niets, maar het spel blaast er lucht mee vooruit. Wie daarin staat waait om, zonder dat er
     * leven af gaat (element Wind). Bereik en breedte zijn keuzes : recht vooruit, en verder dan het blad zelf komt.
     */
    constexpr float GustReach = 7.0f;
    constexpr geom::Arc GustArc { -30, 30, -2.5f, 3.0f };
    constexpr bool Blows(const char* name) { return name != nullptr && std::strcmp(name, "Weapon_Lsword_056") == 0; }

    /* ---- aanrijden ---- */
    enum class Mount : std::uint8_t { None, Horse, Bike };

    /*
     * Kracht van een aanrijding in kwarten hart, 0 = geen schade. own : eigen snelheid ; closing : hoe hard de twee op elkaar af gaan
     * (naast elkaar rijden is geen botsing). Paard : het spel geeft kracht 5, maal 0 in gang 2 en 3 en maal 6 in volle galop
     * (GameRomHorse, AttackPowerMultiplierGear*). Motor : ook kracht 5, maar het spel rekent daar met de stoot ; de grenzen hier zijn
     * een keuze.
     */
    constexpr float GallopMin = 12.3f, BikeMin = 8.0f, BikeFast = 16.0f;
    constexpr int RamPower(Mount mount, float own, float closing) {
        const float speed = own < closing ? own : closing;
        if (mount == Mount::Horse)
            return speed >= GallopMin ? 30 : 0;
        if (mount == Mount::Bike)
            return speed >= BikeFast ? 30 : speed >= BikeMin ? 15 : 0;
        return 0;
    }
    constexpr std::uint64_t RamAgainMs = 3000;   /* zolang niet nog eens dezelfde speler */
    constexpr float FrontLength(Mount mount) { return mount == Mount::Horse ? 1.6f : 1.1f; } /* van Link tot de neus */

}
