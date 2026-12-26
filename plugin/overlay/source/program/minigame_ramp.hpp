#pragma once

#include "minigame_ramp_rules.hpp"

/*
 * Eigen banen voor de minigames : een halfpipe, een vloer of een klimwand die niet in het spel bestaat. De vorm staat in tools/tracks.json,
 * tools/build_tracks.py maakt daar bij de speler zelf een model en een botsing van (acteurs CoopTrack_*). Dit deel zet de stukken neer zolang
 * een minigame erom vraagt, en haalt ze daarna weg. Niets op de kaart, niets in de save, geen haak : elke speler zet zijn eigen baan neer.
 * Alles op de speldraad. In het spel nog niet gezien.
 */
namespace coop::minigame_ramp {

    using Track = minigame_ramp_rules::Track;

    enum class Step : int {
        Off,       /* er is geen baan gevraagd */
        Placing,   /* de stukken in de buurt komen eraan : nog niemand erop zetten */
        Ready,     /* alles in de buurt staat */
        Broken,    /* het spel weigert de stukken (oude mod-bestanden) */
    };

    /* nullptr : deze speler heeft de baan niet. */
    const Track* Find(const char* id);
    /* Zet deze baan neer, of haal hem weg met nullptr. Mag elk beeld. false : hij ontbreekt hier, en dat staat dan een keer in beeld. */
    bool Want(const char* id);
    Step Now();
    /* true : alleen het begin van de baan (het laadscherm wacht erop) ; false : de rest komt erbij. */
    void OnlyStart(bool only);
    /* Daar komt hij na een val terug (laatste poort of start) : bij een lange baan gaat weg wat daarachter ligt. */
    void Back(const float pos[3]);
    /* Er ligt straks niets meer onder hem : nu terug naar de laatste poort. Daarna vanaf die poort MayGo : er ligt weer genoeg. */
    bool MustWait(const float pos[3]);
    bool MayGo(const float pos[3]);
    /* Zo hard gaat Link (m/s), over een kwart seconde. */
    float Speed();
    /* Staat er genoeg om te beginnen, gezien vanaf Link ? */
    bool Long();

    void OnFrame();                                     /* elk beeld */
    void Take(const std::uint8_t* data, long size);     /* config.cpp, bij het opstarten : botw-coop/tracks.bin */

#ifdef COOP_REMOTE_PAD
    /* Proef zonder minigame (warp::DebugTravelNear, x = 9520 + code) : 0..5 naar de start van baan n, 6 halverwege, 7 bovenop de linkerkant,
       8 stand in het logboek, 9 stoppen en terug naar de grond. Wie van de baan valt staat vanzelf weer bij de start. */
    bool DebugCommand(int code);
#endif

}
