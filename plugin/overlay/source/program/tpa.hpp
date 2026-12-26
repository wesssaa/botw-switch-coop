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
 * Met drie of vier spelers eerst aan wie : de stick 1,5 s ingedrukt houden toont een naam, kort klikken geeft de volgende, nog
 * eens 1,5 s kiest hem. De andere stick, of 12 s niets doen, stopt het. Met twee spelers komt die keuze nooit.
 * Vragen van verschillende spelers wachten op elkaar ; ze staan een voor een in beeld.
 * De uitnodiging naar een Divine Beast en de gedeelde tussenfilms blijven zonder vraag teleporteren.
 *
 * Netwerk (relay.py) : TPQ <1 tpa | 2 tpahere> en TPR <1 ja | 0 nee>, door de relay doorgegeven met de afzender.
 * Intrekken : TPR 0 van de vrager zelf (geen nieuw bericht : de relay en oudere plugins kennen alleen 0 en 1 ; een
 * oudere plugin negeert een TPR zonder eigen open vraag).
 * TPH <stick 0..2> <ReportState> <ms> : alleen voor de logboeken, zodat ook bij de ander en in de relay te zien is of het
 * houden begon, te kort was of lukte, en of de vraag in beeld kwam.
 */
namespace coop::tpa {

    enum Kind : int { ToPartner = 1, Here = 2, World = 10 /* + world_rules::Status : vraag van de server over onze save */,
                      Game = 100 /* meedoen met een minigame (minigame_menu.cpp) */ };

    /* Speldraad : zo'n vraag stellen (status 0 : intrekken) ; het antwoord gaat naar worlds::Answer. */
    void AskWorld(int status);
    const char* WorldText(int kind);
    /* Speldraad : "doe je mee met ... ?" stellen of intrekken ; het antwoord gaat naar minigame::Answer. */
    void AskGame(bool open);

    /* TPQ (m_Value : Kind) of TPR (m_Value : 1 ja, 0 nee) ; m_Peer : afzender of ontvanger. */
    struct Wire {
        bool m_Request = false;
        int m_Peer = 0, m_Value = 0;
    };

    /* Een schrijver, een lezer. */
    class WireQueue {
    public:
        bool Push(const Wire& w) {
            const auto head = m_Head.load(std::memory_order_relaxed);
            if (head - m_Tail.load(std::memory_order_acquire) >= Size)
                return false;
            m_Items[head % Size] = w;
            m_Head.store(head + 1, std::memory_order_release);
            return true;
        }
        bool Pop(Wire& w) {
            const auto tail = m_Tail.load(std::memory_order_relaxed);
            if (tail == m_Head.load(std::memory_order_acquire))
                return false;
            w = m_Items[tail % Size];
            m_Tail.store(tail + 1, std::memory_order_release);
            return true;
        }

    private:
        static constexpr std::uint32_t Size = 16;
        Wire m_Items[Size];
        std::atomic<std::uint32_t> m_Head { 0 }, m_Tail { 0 };
    };
    inline WireQueue g_Incoming; /* netwerkdraad -> speldraad */
    inline WireQueue g_Outgoing; /* speldraad -> netwerkdraad */

    enum Side : int { Left = 1, Right = 2 };

    /* Speldraad : linker stick lang ingedrukt. true = afgehandeld (vraag gesteld of beantwoord, of de keuze aan wie is open) ;
       false = de gewone teleport moet gebeuren, naar `to` (0 : de partner). invite : de partner nodigt uit (Divine Beast), dan
       geen vraag. */
    bool OnHoldLeft(bool invite, int& to);

    /* Speldraad : aan wie ? PickClick : korte klik (waar : die was voor de keuze) ; PickDone : lang vastgehouden, geeft de gekozen
       speler of 0 als het stopt ; AskToGo : vraag of we naar hem toe mogen (onwaar : geen vraag nodig, meteen teleporteren). */
    bool Picking();
    bool PickClick(Side side);
    int PickDone(Side side);
    bool AskToGo(int to, bool invite);
    /* Elke draad : de keuze die openstaat. small : hoogstens 23 tekens (onder de minimap), anders 46. */
    bool PickText(char* out, std::size_t cap, bool small);

    /* Speldraad : de partner wacht op ons ja of nee (de linker stick is dan het antwoord). */
    bool HasIncoming();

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
    inline std::atomic<int> g_OpenQuestion { 0 }, g_OpenFrom { 0 };

    /* Speldraad, bij elke padlezing : houdt de klik van de rechter stick vast zoals warp::FilterPad die van de linker. */
    std::uint64_t FilterPad(std::uint64_t buttons);

    /* Speldraad, elk beeld. */
    void OnFrame();

}
