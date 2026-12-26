#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

/*
 * Gedeelde rupees : de spelers hebben een portemonnee. Wat de een verdient of uitgeeft, verandert ook bij de ander.
 * De rest (inventaris, voortgang, save) blijft per speler.
 *
 * Bron : de gehele GameData-vlag CurrentRupee (flags::ReadSavedS32 / WriteSavedS32, speldraad).
 *
 * Protocol (relay.py is de baas en bewaart het totaal in zijn state-JSON, "rupees") :
 *   plugin -> relay  RUPJ <waarde> <volgnr>   binnenkomst : eigen stand. Geen portemonnee : totaal = waarde,
 *                                             anders totaal = max(totaal, waarde) (nooit geld kwijt).
 *   plugin -> relay  RUP <delta> <volgnr>     eigen verandering sinds de laatst bekende stand.
 *   relay -> plugin  RUPT <totaal> <ack>      nieuw totaal, naar iedereen in de portemonnee (ook de afzender).
 *                                             ack = hoogste volgnr van DEZE ontvanger dat al in het totaal zit.
 *   plugin -> relay  RUPW <teller|-> <volgnr> vlak voor RUPJ : de eigen teller van deze spelstand (- : niet bekend).
 *   plugin -> relay  RUPK <geld> <volgnr>     vlak voor RUP : zoveel van die verandering is gevonden geld.
 *   relay -> plugin  RUPN <teller> <ack>      na RUPJ, voor RUPT : de eigen teller zoals de relay hem kent.
 *
 * Save laden (Game Over, zelf laden, spel sluiten zonder opslaan) : elke opslag bewaart de eigen teller (saves::Money) : alles
 * wat deze speler betaalde of met verkopen verdiende. De relay houdt hem ook bij en draait bij RUPJ het verschil terug. Van de
 * anderen verandert er niets. Gevonden geld (kist, opgeraapt, beloning) telt niet mee en blijft dus : de kist is bij iedereen al
 * open. Is niet zeker welke save het is, of is de relay of de mod ouder, dan gaat er niets terug.
 *
 * Het volgnr is facultatief voor de relay (een nep-client mag "RUP 50" sturen), totaal 0..999999, |delta| <= 999999.
 *
 * Gelijktijdige veranderingen (speldraad, elke ~0,5 s) :
 *   - E = de stand die wij het laatst in het spel lazen of schreven. Leest het spel G != E, dan gaat
 *     RUP (G - E) met een nieuw volgnr de deur uit, komt (volgnr, delta) in de lijst "onbevestigd" en wordt E = G.
 *   - Bij RUPT (totaal, ack) : eerst G lezen en een eventuele nieuwe eigen verandering versturen (zie hierboven), dan
 *     de onbevestigde deltas met volgnr <= ack weggooien (die zitten al in het totaal). Doel = totaal + som van de
 *     overige onbevestigde deltas : de relay telt ze straks mee (TCP houdt de volgorde, de relay is een draad), dus
 *     een RUPT maakt een lokale aankoop tussen verzenden en ontvangen niet ongedaan. Twee deltas tegelijk van beide
 *     kanten tellen bij de relay gewoon op; elke kant komt op hetzelfde laatste totaal uit.
 *   - Alleen de laatste RUPT telt (latere totalen vervangen eerdere); schrijven wacht tijdens een save
 *     (saves::SaveBusy) en tijdens een gebeurtenis/winkelgesprek (cutscene::IsEventActive), lezen niet.
 *   - Binnenkomst (nieuwe verbinding, of terug in de wereld met een andere stand dan E, bv. na een save laden) :
 *     onbevestigd leeg, E = G, RUPJ G met een nieuw volgnr. Een RUPT met ack lager dan dat volgnr is van voor de
 *     binnenkomst en wordt genegeerd. Berichten van een oude verbinding gaan niet meer de deur uit (sessienummer).
 *   - Storing, zelfde spel : RUPJ met het laatste gedeelde totaal (dat kent de relay, dus zijn totaal blijft staan) en
 *     daarna RUP met alles wat er zonder verbinding bij kwam of af ging. Zo telt ook dat precies een keer.
 *   - Vlak voor een laadscherm wordt de stand nog een keer gelezen. De boekhouding zelf staat in rupee_rules.hpp.
 *
 * Instelling : share_rupees=0 in botw-coop.txt zou dit uitzetten. De regel wordt (nog) niet hier gelezen :
 * config.cpp is van een andere module ; g_ShareRupees staat klaar om daar gezet te worden.
 */
namespace coop::rupees {

    inline bool g_ShareRupees = true;

    /* Speldraad, elk beeld (zelf beperkt tot ~2 keer per seconde). */
    void OnFrame();

    /* Netwerkdraad : nieuwe sessie bij de relay (WELCOME), verbinding weg. */
    void OnConnected();
    void OnDisconnected();

    /* Netwerkdraad : RUPT-regel verwerkt (true), andere regel (false). */
    bool OnLine(const char* line);

    /* Netwerkdraad : volgende te versturen regel (met '\n') in out ; lengte, 0 als er niets is. */
    int TakeLine(char* out, std::size_t size);

}
