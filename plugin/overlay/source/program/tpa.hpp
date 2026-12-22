#pragma once

#include "hold_button.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>

/*
 * Teleporteren met toestemming (tpa / tpahere), helemaal in het spel:
 *   - linker stick 1,5 s ingedrukt houden = tpa : "mag ik naar je toe?" (met tp_consent=1, standaard ; met 0 teleport
 *     je zoals vroeger meteen) ;
 *   - rechter stick 1,5 s ingedrukt houden = tpahere : "kom je naar mij?" ;
 *   - wie een vraag krijgt : linker stick 1,5 s ingedrukt houden = ja, rechter stick 1,5 s = nee ; overal, ook in een menu, op een paard of in een gesprek. Bij tpahere teleport je zelf naar de ander, zodra
 *     dat kan. Zonder antwoord vervalt de vraag na 2 minuten ;
 *   - dezelfde stick nog eens 1,5 s terwijl je eigen vraag open staat : vraag intrekken.
 * De vraag blijft in beeld zolang hij open is : als banner (notify::TagTpaIn), onder de minimap en in het pauzemenu
 * (partner_ui.cpp). Een tweede gelijke TPQ terwijl hij open staat wordt genegeerd. Zodra hij is
 * afgehandeld (antwoord, verlopen, ingetrokken, partner weg) gaan zijn banners die nog wachten uit de wachtrij
 * (notify::Cancel) en worden ze niet herhaald.
 * Loslaten voor de 1,5 s om is : de klik gaat gewoon naar het spel (hurken / verrekijker).
 * De uitnodiging naar een Divine Beast en de gedeelde tussenfilms blijven zonder vraag teleporteren.
 *
 * Netwerk (relay.py) : TPQ <1 tpa | 2 tpahere> en TPR <1 ja | 0 nee>, door de relay doorgegeven met de afzender.
 * Intrekken : TPR 0 van de vrager zelf (geen nieuw bericht : de relay en oudere plugins kennen alleen 0 en 1 ; een
 * oudere plugin negeert een TPR zonder eigen open vraag).
 * TPH <stick 0..2> <ReportState> <ms> : alleen voor de logboeken, zodat ook bij de ander en in de relay te zien is of het
 * houden begon, te kort was of lukte, en of de vraag in beeld kwam.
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
    inline std::atomic<int> g_OutRequestTo { 0 }, g_OutAnswerTo { 0 };  /* ontvanger, gezet voor het bericht zelf */

    /* Speldraad : linker stick lang ingedrukt. true = afgehandeld (vraag gesteld of beantwoord) ; false = de gewone
       teleport naar de partner moet gebeuren. invite : de partner nodigt uit (Divine Beast), dan geen vraag. */
    bool OnHoldLeft(bool invite);

    /* Speldraad : de partner wacht op ons ja of nee (de linker stick is dan het antwoord). */
    bool HasIncoming();

    enum Side : int { Left = 1, Right = 2 };
    enum ReportState : int { HoldStarted = 0, HoldBroken = 1, HoldDone = 2, QuestionShown = 3 };

    /* Speldraad, elke padlezing : voortgang van het houden tonen, loggen en melden. */
    void NoteHold(Side side, coop::HoldButton::Event event, const coop::HoldButton& button);

    /* Elke draad : bezig met houden ("Ja: houden |||||....."), onwaar als dat niet zo is. Hoogstens 23 tekens. */
    bool HoldText(char* out, std::size_t cap);
    inline std::atomic<int> g_Holding { 0 };  /* Side * 1000 + procent, 0 = niet */

    /* Netwerkdraad : TPH van de partner, en de volgende om te versturen. */
    void OnReport(int from, int side, int state, int ms);
    bool TakeReport(int& side, int& state, int& ms);

    /* Open vraag van de partner voor de schermen (partner_ui.cpp) : 0 geen, anders Kind. */
    inline std::atomic<int> g_OpenQuestion { 0 };

    /* Speldraad, bij elke padlezing : houdt de klik van de rechter stick vast zoals warp::FilterPad die van de linker. */
    std::uint64_t FilterPad(std::uint64_t buttons);

    /* Speldraad, elk beeld. */
    void OnFrame();

}
