#pragma once

#include "mail.hpp"

#include <atomic>
#include <cstdint>

/*
 * Kleding voor allebei (demande de l'utilisateur, 2026-12-20 : « als de ander die al heeft... », bijvoorbeeld de
 * Warm Doublet van de oude man, nodig voor de koude shrine op het plateau). Een kledingstuk dat de een in deze sessie
 * krijgt (kist, quest, beloning, winkel), komt ook in de tas van de ander, als die het nog niet heeft (in geen enkele
 * versie).
 *
 * Ook sleutelvoorwerpen (soort 9 in de tas, item_share_rules.hpp) : bericht KITM <naam>. Kisten zelf worden niet gedeeld :
 * iedereen opent zijn eigen kist en krijgt de inhoud. Wapens, materiaal en geld uit een kist gaan nooit naar de ander ; ligt
 * er kleding in die we al van de partner kregen, dan gaat het tweede stuk weer weg.
 *
 * - Alleen nieuwe stukken : de tas wordt een keer opgenomen, bij de eerste verbinding (geen overdracht van wat er al was).
 *   Tot nl.7.10 gebeurde dat na elk laadscherm : wat iemand er net voor kreeg, ging dan niet naar de ander.
 * - Ontvangen stukken die door het laden van een oudere save weg zijn, komen terug.
 * - Alleen de basisversie (niet verbeterd bij een Grote Fee) : een verbetering wordt niet gedeeld
 *   (botw-coop/combat-stats.txt, keten NextRankName).
 * - Bericht ARMR <naam> ; niets wordt toegepast tijdens een filmpje of laadbeurt (in de wachtrij).
 * Reglage : share_armor=0 (kleding) en share_keyitems=0 (sleutelvoorwerpen) dans romfs/botw-coop.txt.
 */
namespace coop::item_share {

    struct Msg {
        char m_Name[48] = {};
        std::int32_t m_From = 0;
        std::uint64_t m_Mail = 0; /* bevestigd bezorgd (mail.hpp) : melden als het in de tas zit */
    };

    class Queue {
    public:
        bool Push(const Msg& c) {
            const auto head = m_Head.load(std::memory_order_relaxed);
            const auto next = (head + 1) % Capacity;
            if (next == m_Tail.load(std::memory_order_acquire))
                return false;
            m_Items[head] = c;
            m_Head.store(next, std::memory_order_release);
            return true;
        }
        bool Pop(Msg& out) {
            const auto tail = m_Tail.load(std::memory_order_relaxed);
            if (tail == m_Head.load(std::memory_order_acquire))
                return false;
            out = m_Items[tail];
            m_Tail.store((tail + 1) % Capacity, std::memory_order_release);
            return true;
        }

    private:
        static constexpr std::uint32_t Capacity = 64;
        Msg m_Items[Capacity];
        std::atomic<std::uint32_t> m_Head { 0 };
        std::atomic<std::uint32_t> m_Tail { 0 };
    };

    inline Queue g_Outgoing; /* fil du jeu -> fil reseau */
    inline Queue g_Incoming; /* fil reseau -> fil du jeu */

    /* Fil du jeu : dit stuk komt van de partner zelf (transfers.cpp), niet terugsturen. */
    void MarkKnown(const char* name);

    /* Fil du jeu : "ARMR|KITM <speler of 0> <naam>" via de bevestigde bezorging. */
    coop::mail::Result OnMail(std::uint64_t id, const char* line);

    /* Fil du jeu, a chaque image. */
    void OnFrame();

    /* Een kist ging hier open (zijn vlag werd 1). Fil du jeu (flags.cpp). */
    void OnChestOpened(std::uint32_t flagHash);

}
