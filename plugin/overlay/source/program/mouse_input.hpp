#pragma once

#include "mouse_rules.hpp"

/*
 * Spelen met toetsenbord en muis. De toetsen gaan gewoon via Ryujinx ; de muis en een tweede toets op dezelfde knop komen van de
 * launcher op deze pc (net_probe.cpp leest ze, alleen 127.0.0.1, alleen als mouse_port in botw-coop.txt staat).
 */
namespace coop::mouse_input {

    /* Netwerkdraad : de nieuwste stand van de launcher, of de verbinding is weg. */
    void Store(const coop::mouse::Sample& sample);
    void Lost();

    struct Output {
        std::uint64_t m_Buttons = 0;           /* erbij, ook de richtingsbits van de stick */
        int m_StickRX = 0, m_StickRY = 0;
        bool m_Stick = false;                  /* m_StickRX/RY gelden, ook als ze nul zijn */
    };

    /* Speldraad, voor de verbonden controller : wat er bij de knoppen van Ryujinx komt. false : er is geen muis. */
    bool Read(std::uint64_t buttons, Output& out);

    /* Bij het opstarten : de muis draait de camera's van het spel rechtstreeks. Zonder muis verandert er niets. */
    void Install();

}
