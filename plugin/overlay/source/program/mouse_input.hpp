#pragma once

#include "mouse_menu_rules.hpp"
#include "mouse_moves_rules.hpp"
#include "mouse_rules.hpp"
#include "situation_rules.hpp"

/*
 * Spelen met toetsenbord en muis. De toetsen gaan gewoon via Ryujinx ; de muis en een tweede toets op dezelfde knop komen van de
 * launcher op deze pc (net_probe.cpp leest ze, alleen 127.0.0.1, alleen als mouse_port in botw-coop.txt staat).
 */
namespace coop::mouse_input {

    /* Netwerkdraad : de nieuwste stand van de launcher, of de verbinding is weg. */
    void Store(const coop::mouse::Sample& sample);
    void Lost();
    /* Netwerkdraad : de namen van de toetsen (regel K). Lost vergeet ze ook. */
    void StoreKeys(const coop::mouse::Keys& keys);

    struct Output {
        std::uint64_t m_Buttons = 0;           /* erbij, ook de richtingsbits van de stick */
        int m_StickRX = 0, m_StickRY = 0;
        bool m_Stick = false;                  /* m_StickRX/RY gelden, ook als ze nul zijn */
        int m_StickLX = 0, m_StickLY = 0;      /* in een menu : de keuze opschuiven ; nul is niets doen */
        bool m_Own = false;                    /* een eigen indeling geldt : m_Sticks in plaats van wat Ryujinx geeft (situation::Instead) */
        std::uint32_t m_Sticks = 0;
        std::uint64_t m_Dead = 0;              /* deze knoppen gaan eraf, als allerlaatste */
    };

    /* Speldraad, voor de verbonden controller : wat er bij de knoppen van Ryujinx komt. false : er is geen muis. */
    bool Read(std::uint64_t buttons, Output& out);

    /* Elke draad : de situatie waarvoor deze speler eigen toetsen heeft. In een menu of gesprek de gewone ; Under vergeet dat, voor de
       bladzijde Systeem die dan juist het rijden uitlegt. */
    situation::Kind Situation();
    situation::Kind Under();
    /* Netwerkdraad : het nummer dat de launcher nog moet weten, of -1. first : net verbonden. */
    int SituationToTell(bool first);

    /* Speldraad (mouse_moves.cpp) : bogen verder sinds de vorige keer, en of de toets voor whistle sprinten nu vast is. */
    int TakeBowPlaces();
    bool WhistleHeld();

    /* Elke draad : de muis van deze speler bestuurt nu het spel. */
    bool MouseActive();
    /* Elke draad : deze speler heeft toetsenbord en muis, en dit zijn zijn toetsen. false : tekst van de controller. */
    bool ReadKeys(coop::mouse::Keys& out);
    /* Elke draad : wat er in beeld is, voor de knopplaatjes. None ook als er geen muis is. */
    coop::mouse::Screen InView();
    /* De teksten bij vasthouden (mouse_moves_rules.hpp), in de taal van de launcher. false : idem, out blijft zoals hij was. */
    bool KeyText(char* out, std::size_t cap, int max, coop::mouse::Ask ask);
    bool KeyQuestion(char* out, std::size_t cap, int max, const char* question, coop::mouse::Ask ask);

    /* Bij het opstarten : de muis draait de camera's van het spel rechtstreeks. Zonder muis verandert er niets. */
    void Install();

}
