#pragma once

#include <atomic>
#include <cstdint>

#include "seqvalue.hpp"
#include "spatial_scope.hpp"

/*
 * Voertuig bij de partner-pop : motor (Master Cycle Zero) of paraglider.
 *
 * Zonder dit reed de pop "op niets" : alleen de rij-animatie, geen motor, en half in de grond
 * (test 21-12-2026).
 *
 * - Lokale speler, 10 keer per seconde : zit Link op de motor (anim_state Bike of Wheelie), dan zoekt hij
 *   het acteur GameROMMotorcycle vlak bij Link en stuurt zijn matrix in het referentiekader van Link :
 *   VEH <soort> <12 waarden>. Zo komen hoogte, kanteling in bochten en de wheelie mee.
 * - Partner : acteur CoopBike (tools/build_puppet.py, alleen het model van de motor), elk beeld op die plek
 *   in het referentiekader van de pop gezet. Soort 0 = geen voertuig : het acteur wordt weggehaald.
 *
 * Een oudere plugin negeert VEH (geen motor te zien, zoals voorheen).
 *
 * Geparkeerd (nl.7.9) : zit Link er niet op maar staat zijn motor nog in de wereld, dan stuurt hij de wereldplek :
 *   VPRK <soort> <12 waarden> <scene>, 1 keer per seconde en meteen als de motor beweegt ; soort 0 = geen motor meer.
 * De ander zet daar een tweede CoopBike neer, los van de pop. Dat acteur heeft geen botsing en geen knoppen (alleen het
 * model) : opstappen kan niet, en de eigen motor (GameROMMotorcycle) wordt nooit aangeraakt. Een oudere relay of plugin
 * negeert VPRK.
 */
namespace coop::vehicle {

    enum Kind : std::uint32_t { None = 0, Bike = 1, Glider = 2, GliderVagrant = 3, KindCount };

    struct Pose {
        std::uint32_t m_Kind = None;
        float m_Rel[12] = {};      /* matrix 3x4 (rijen) van het voertuig in het referentiekader van Link */
    };

    struct Parked {
        coop::session::SpatialScope m_Scope;   /* lokaal : alleen de scene ; van de partner : ook zijn bezoek */
        std::uint64_t m_TimeMs = 0;            /* ontvangst */
        std::uint32_t m_Kind = None;           /* None of Bike */
        float m_Mtx[12] = {};                  /* matrix 3x4 (rijen) in de wereld */
    };

    /* Geschreven door de spelthread, gelezen door de netwerkthread. */
    inline SeqValue<Parked> g_LocalParked;
    /* Geschreven door de netwerkthread (VPRK van de partner), gelezen door de spelthread. */
    inline SeqValue<Parked> g_RemoteParked;

    /* Geschreven door de spelthread, gelezen door de netwerkthread. */
    inline SeqValue<Pose> g_Local;
    /* Geschreven door de netwerkthread (VEH van de partner), gelezen door de spelthread. */
    inline SeqValue<Pose> g_Remote;

#ifdef COOP_REMOTE_PAD
    /* Testgereedschap : PAD met alleen bit 50 zet een echte motor voor Link neer. De duur kiest iets anders : 101 een paard
       (Epona), 102 regen aan of uit. Een verzoek : volgnummer * 1000 + duur. */
    inline std::atomic<int> g_TestSpawn { 0 };
#endif

    /* Laatste waarde, met een begrensd aantal pogingen (zie weapons.hpp, PoseSlot). */
    Pose ReadLocal();

    /* Spelthread, elk beeld (lokale speler). */
    void OnFrameLocal();
    /* Spelthread : Link zit op zijn motor en die staat ook echt bij hem. */
    bool OnBike();

    /* Spelthread, elk beeld dat de pop bestaat en geplaatst is. */
    void OnFramePuppet(const float puppetMtx[12]);

    /* Spelthread, elk beeld : geparkeerde motor van de partner, ook als de pop er niet is. */
    void OnFrameParked();

    /* Pop weg (laden, verbergen, andere scene) : voertuig ook weg, of vergeten als de wereld het al heeft gewist. */
    void RemoveAll(bool deleteActors);

}
