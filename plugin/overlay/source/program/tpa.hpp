#pragma once

#include <atomic>
#include <cstdint>

/*
 * Teleporteren met toestemming (tpa / tpahere), helemaal in het spel:
 *   - linker stick 1,5 s ingedrukt houden = tpa : "mag ik naar je toe?" (met tp_consent=1, standaard ; met 0 teleport
 *     je zoals vroeger meteen) ;
 *   - rechter stick 1,5 s ingedrukt houden = tpahere : "kom je naar mij?" ;
 *   - wie een vraag krijgt : linker stick 1,5 s = ja (bij tpahere teleport je zelf meteen naar de ander), rechter stick
 *     1,5 s = nee. Zonder antwoord vervalt de vraag na 25 s bij de ontvanger en na 30 s bij de vrager ;
 *   - dezelfde stick nog eens 1,5 s terwijl je eigen vraag open staat : vraag intrekken.
 * De vraag wordt een keer getoond (een tweede gelijke TPQ terwijl hij open staat wordt genegeerd). Zodra hij is
 * afgehandeld (antwoord, verlopen, ingetrokken, partner weg) gaan zijn banners die nog wachten uit de wachtrij
 * (notify::Cancel) en worden ze niet herhaald.
 * Een korte klik op een stick gaat gewoon naar het spel (hurken / verrekijker).
 * De uitnodiging naar een Divine Beast en de gedeelde tussenfilms blijven zonder vraag teleporteren.
 *
 * Netwerk (relay.py) : TPQ <1 tpa | 2 tpahere> en TPR <1 ja | 0 nee>, door de relay doorgegeven met de afzender.
 * Intrekken : TPR 0 van de vrager zelf (geen nieuw bericht : de relay en oudere plugins kennen alleen 0 en 1 ; een
 * oudere plugin negeert een TPR zonder eigen open vraag).
 */
namespace coop::tpa {

    enum Kind : int { ToPartner = 1, Here = 2 };

    /* Netwerkdraad -> speldraad : laatst ontvangen vraag en antwoord (volgnummer telt op). */
    inline std::atomic<int> g_InRequestFrom { 0 }, g_InRequestKind { 0 };
    inline std::atomic<std::uint32_t> g_InRequestSeq { 0 };
    inline std::atomic<int> g_InAnswerFrom { 0 }, g_InAnswerYes { 0 };
    inline std::atomic<std::uint32_t> g_InAnswerSeq { 0 };

    /* Speldraad -> netwerkdraad : te verzenden vraag (soort, 0 = niets) en antwoord (1 nee, 2 ja, 0 niets). */
    inline std::atomic<int> g_OutRequest { 0 };
    inline std::atomic<int> g_OutAnswer { 0 };

    /* Speldraad : linker stick lang ingedrukt. true = afgehandeld (vraag gesteld of beantwoord) ; false = de gewone
       teleport naar de partner moet gebeuren. invite : de partner nodigt uit (Divine Beast), dan geen vraag. */
    bool OnHoldLeft(bool invite);

    /* Speldraad : de partner wacht op ons ja of nee (de linker stick is dan het antwoord). */
    bool HasIncoming();

    /* Speldraad, bij elke padlezing : houdt de klik van de rechter stick vast zoals warp::FilterPad die van de linker. */
    std::uint64_t FilterPad(std::uint64_t buttons);

    /* Speldraad, elk beeld. */
    void OnFrame();

}
