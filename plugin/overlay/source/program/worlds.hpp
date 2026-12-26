#pragma once

#include "world_rules.hpp"

#include <cstddef>
#include <cstdint>

/*
 * Wereld-ID (25-12-2026). Elke co-op-wereld heeft een nummer : de server bewaart het bij de gedeelde voortgang, en elke spelstand
 * bewaart het in zijn eigen bijlage (saves.cpp, WorldMark). Zolang die twee niet kloppen wordt er niets gedeeld, in geen van beide
 * richtingen (tools/relay.py, WORLD_IN / WORLD_OUT). Zo kan een oude wereld nooit ongevraagd in een nieuwe terechtkomen.
 *   server  CAP WRLD 1 <wereld>       : zijn wereld ; opnieuw als die verandert
 *   mod     WRLD <kenmerk> <voortgang> : kenmerk van de spelstand (nullen : geen) ; voortgang -1 : nog niet bekend
 *   server  WRLD <Status> <wereld>
 *   mod     WRLA <0|1>                 : antwoord van de speler
 *   mod     WRLE                       : alles wat al op 1 stond is verstuurd (net_probe.cpp)
 * Elke speler krijgt alleen de vraag over zijn eigen spelstand ; die staat in tpa.cpp (sticks). Een oudere server kent dit niet : dan loopt alles zoals vroeger.
 */
namespace coop::worlds {

    /* Netwerkdraad. */
    void OnConnection(bool open);                       /* toegelaten, of weg */
    bool OnLine(const char* line);
    int TakeLine(char* out, std::size_t size);          /* 0 : niets te versturen */
    bool Shared();                                      /* elke draad : de voortgang van deze spelstand wordt gedeeld */
    bool Known();                                       /* de server kent wereldkenmerken */
    bool Apart();                                       /* de server zei : hoort er (nog) niet bij ; ook in een minigame */
    bool CanClose();                                    /* geen verbinding, of een server die het delen kan stilzetten */
    bool ClosedKnown();                                 /* in een minigame : geen verbinding, of het is over deze verbinding gemeld */
    bool TakeRejoin();                                  /* net toegelaten : opnieuw verbinden, dan komt alles vanzelf goed binnen */

    /* Speldraad. */
    void OnFrame();
    void Answer(bool yes);

}
