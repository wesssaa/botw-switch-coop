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

    /* Geschreven door de spelthread, gelezen door de netwerkthread. */
    inline SeqValue<Pose> g_Local;
    /* Geschreven door de netwerkthread (HORS van de partner), gelezen door de spelthread. */
    inline SeqValue<Pose> g_Remote;

    /* Netwerkthread : laatste waarde, met een begrensd aantal pogingen. */
    Pose ReadLocal();

    /* Spelthread, elk beeld (lokale speler). */
    void OnFrameLocal();

    /* Spelthread, elk beeld dat de pop geplaatst is. riderSequence : reeks van de ruiter ; restart : die begon dit beeld
       (opnieuw). true : er kwam een onderdeel bij, laat ruiter en paard samen opnieuw beginnen. */
    bool OnFramePuppet(const float puppetMtx[12], const char* riderSequence, bool restart);

    /* Pop weg : onderdelen ook weg, of vergeten als de wereld ze al heeft gewist. */
    void RemoveAll(bool deleteActors);

}
