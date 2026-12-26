#pragma once

#include "arrow_rules.hpp"
#include "rune_share.hpp"
#include "spatial_scope.hpp"

#include <cstdint>

/*
 * Pijlen van de partner in de vlucht.
 *
 * - eigen speler : elke pijl die van de boog vertrekt (acteurs NormalArrow, FireArrow...) wordt gevolgd tot hij inslaat ;
 *   ARRW <fase> <soort> <nr> <plek x y z> <snelheid x y z> <scene>, fase en soort zie arrow_rules.hpp ;
 * - partner : een kopie zonder natuurkunde, AI, chemie of interactie (acteur CoopShot_<pijl>, tools/build_puppet.py) vliegt
 *   dezelfde weg, met de eigen effecten en geluiden van die pijl. Hij doet niets in de wereld : geen schade, geen vuur, niet
 *   op te rapen. De schade telt dus alleen bij de schutter (en via pvp.cpp als elkaar raken aan staat), het vuur via fire.cpp.
 *
 * Een acteur maken duurt een halve seconde of langer. De partner meldt daarom welke pijl hij heeft uitgerust (fase 0,
 * met het aantal per schot, elke 5 s en bij wisselen) ; de kopieen staan dan al onzichtbaar klein klaar.
 */
namespace coop::arrows {

    struct Msg {
        coop::session::SpatialScope m_Scope;
        std::uint32_t m_Phase = 0, m_Kind = 0, m_Number = 0;
        float m_Pos[3] = {}, m_Velocity[3] = {};
        std::uint64_t m_TimeMs = 0;     /* alleen bij het sturen */
        std::uint32_t m_Row = 0;        /* alleen bij ontvangst : rij van de schutter (players.hpp) */
    };
    /* Ieder telt zijn pijlen vanaf 1 : met de rij erbij is een nummer van een schutter. Rij 0, de enige partner : ongewijzigd. */
    constexpr std::uint32_t FlightNumber(std::uint32_t row, std::uint32_t number) { return row << 16 | number; }
    constexpr std::uint64_t MaxAgeMs = 500; /* langer in de rij : niet meer sturen */
    inline coop::rune_share::Queue<Msg, 128> g_Outgoing, g_Incoming;

    /* Speldraad, elk beeld, na weapons en fire. */
    void OnFrame();

}
