#pragma once

#include "mouse_moves_rules.hpp"

#include <cstddef>
#include <cstdint>

/*
 * Toetsenbord en muis, wat de launcher alleen vraagt en de mod in het spel doet : een andere boog pakken en whistle sprinten.
 *
 * De boog wisselt rechtstreeks in de tas (game::EquipPouchItem), zoals het snelmenu het zelf doet, zonder ZR na te doen : er is dan ook
 * geen ZR om los te laten, en dus geen schot. Wie al richt houdt ZR zelf vast.
 */
namespace coop::mouse_moves {

    /* Speldraad, elk beeld. */
    void OnFrame();

    /* Speldraad, voor de knoppen van een verbonden controller : wat er voor whistle sprinten bij komt en af gaat. */
    struct Press {
        bool m_Active = false;
        std::uint64_t m_Clear = 0, m_Add = 0;
    };
    Press Whistle(std::uint64_t buttons, int stickX, int stickY);

    /* Elke draad : kort de naam van de gekozen boog, voor onder de minimap. false : niets te tonen. */
    bool BowText(char* out, std::size_t cap);

#ifdef COOP_TEST_KIT
    /* Netwerkdraad : ander ritme, om te meten (regel R van muis-nep.py). */
    void SetRhythm(const coop::mouse::Rhythm& rhythm);
    /* Netwerkdraad : drie bogen en twintig pijlen in de tas (regel G), want een nieuwe partij heeft er geen. */
    void AskTestBows();
#endif

}
