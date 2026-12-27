#pragma once

#include <cstdint>

#include "seqvalue.hpp"

/*
 * Paard onder de partner-pop : lijf, manen, zadel en teugels (losse acteurs, zoals in het spel).
 *
 * - Lokale speler, 10 keer per seconde : rijdt Link (anim_state Horse), dan zoekt hij het paard onder zich en de manen,
 *   het zadel en de teugels daarbij, en stuurt :
 *   HORS <lijf> <vacht> <manen> <zadel> <teugels> <12 waarden : matrix van het paard in het referentiekader van Link>.
 *   De eerste vijf hexadecimaal, 0 = niet aanwezig ; lijf 0 = geen paard.
 * - Partner : modelacteurs CoopHorse_*, CoopMane_*, CoopSaddle_*, CoopReins_* (tools/build_puppet.py), alle op dezelfde
 *   matrix. De gang volgt uit de reeks van de ruiter (remote_actor.cpp) : er wordt maar op een plek gekozen.
 *
 * Een oudere plugin of relay negeert HORS, en zonder de gemaakte acteurs is er alleen geen paard te zien.
 *
 * Afgestapt (nl.7.9) : het laatst bereden paard wordt onthouden (acteur en procesnummer) en gevolgd :
 *   HPRK <lijf> <vacht> <manen> <zadel> <teugels> <12 waarden : wereldmatrix> <scene>, 1 keer per seconde en tot 5 keer
 *   per seconde als het loopt ; lijf 0 = weg. De ander ziet een los model zonder botsing en zonder knoppen : opstappen
 *   kan niet, en zijn eigen paard (GameRomHorse*) blijft onaangeraakt.
 *
 * nl.7.12 : is het paard niet geladen (ver weg, na het laden), dan blijft de laatste plek gelden (horse_follow.hpp). De
 *   ontvanger onthoudt hem ook als de partner even in een andere scene is, tot lijf 0 of tot de partner weg is. Onder de
 *   ruiter en losgelaten is het een en hetzelfde model : bij op- en afstappen wordt niets gewist en opnieuw gemaakt.
 *
 * V1.2 (g_LooseHorses) : het paard dat het spel na het laden bij de speler neerzet telt meteen als zijn paard, ook voor hij erop zat.
 *   En een tweede los paard, zolang het bij hem geladen is : het vorige waar hij op reed, of zijn Epona. HPR2, zelfde velden als HPRK.
 */
namespace coop::horse {

    enum Body : std::uint32_t { BodyNone = 0, BodyHorse, BodyLarge, BodyDonkey, BodyBone, BodyNushi, BodyCount };

    /* Vacht (alleen BodyHorse) : 0..29 Docile, 30..59 Touchy (beeld van de kleurclip), dan Epona en het paard van Zelda. */
    constexpr std::uint32_t CoatFrames = 30, CoatEpona = 60, CoatZelda = 61, CoatCount = 62;
    constexpr std::uint32_t ManeCount = 12;    /* 1 Horse_Link_Mane, 2..10 = _01.._09, 11 = _00L */
    constexpr std::uint32_t SaddleCount = 11;  /* 1..7 = 00..06, 8 = 10, 9 = 00L, 10 = 00S */
    constexpr std::uint32_t ReinsCount = 10;   /* als het zadel, zonder 00S */

    struct Look {
        std::uint32_t m_Body = BodyNone;
        std::uint32_t m_Coat = 0;
        std::uint32_t m_Mane = 0;
        std::uint32_t m_Saddle = 0;
        std::uint32_t m_Reins = 0;
        bool operator==(const Look&) const = default;
    };

    struct Pose {
        Look m_Look;
        float m_Rel[12] = {};   /* matrix 3x4 (rijen) van het paard in het referentiekader van Link */
    };

    constexpr bool Valid(const Look& l) {
        return l.m_Body < BodyCount && l.m_Coat < CoatCount && l.m_Mane < ManeCount && l.m_Saddle < SaddleCount && l.m_Reins < ReinsCount;
    }

    struct Parked {
        std::uint64_t m_StageRevision = 0;     /* alleen lokaal */
        std::uint64_t m_TimeMs = 0;            /* ontvangst */
        int m_From = 0;                        /* alleen van de partner : zijn nummer en de scene */
        char m_Stage[64] = {};
        Look m_Look;
        float m_Mtx[12] = {};                  /* matrix 3x4 (rijen) in de wereld */
    };

    /* Geschreven door de spelthread, gelezen door de netwerkthread. */
    inline SeqValue<Parked> g_LocalParked;
    /* Geschreven door de netwerkthread (HPRK van de partner), gelezen door de spelthread. */
    inline SeqValue<Parked> g_RemoteParked;
    /* Net zo, voor het tweede losse paard (HPR2). */
    inline SeqValue<Parked> g_LocalSecond;
    inline SeqValue<Parked> g_RemoteSecond;

    /* Geschreven door de spelthread, gelezen door de netwerkthread. */
    inline SeqValue<Pose> g_Local;
    /* Geschreven door de netwerkthread (HORS van de partner), gelezen door de spelthread. */
    inline SeqValue<Pose> g_Remote;

    /* Netwerkthread : laatste waarde, met een begrensd aantal pogingen. */
    Pose ReadLocal();

    /* Netwerkthread : HPRK (second : HPR2) van de partner, al gecontroleerd. */
    void ReceiveParked(const Parked& p, bool second);
    /* Netwerkthread : geen verbinding of partner weg. */
    void ForgetRemote();

    /* Spelthread, elk beeld (lokale speler). */
    void OnFrameLocal();
    /* Speldraad : Link rijdt en het paard is ook echt onder hem gevonden. */
    bool OnHorse();

    /* Spelthread, elk beeld dat de pop geplaatst is. riderSequence : reeks van de ruiter ; restart : die begon dit beeld
       (opnieuw). true : er kwam een onderdeel bij, laat ruiter en paard samen opnieuw beginnen. */
    bool OnFramePuppet(const float puppetMtx[12], const char* riderSequence, bool restart, float speed);

    /* Spelthread, elk beeld, na de pop : het achtergelaten paard van de partner, en de overgang van en naar rijden. */
    void OnFrameParked();

    /* Het paard waar onze speler op rijdt of het laatst op reed, 0 als het niet geladen is. Spelthread. */
    std::uintptr_t OwnActor(std::uint32_t& id);
    /* Zadel of teugels op dit paard ? Dan komt het uit een stal. Loopt langs alle acteurs. Spelthread. */
    bool HasTack(std::uintptr_t actor);
    /* Nummer van de vacht zoals het spel het bewaart, -1 als het er niet is. */
    int CollarOf(std::uintptr_t actor);

    /* Pop weg : onderdelen ook weg, of vergeten als de wereld ze al heeft gewist. */
    void RemoveAll(bool deleteActors);

}
