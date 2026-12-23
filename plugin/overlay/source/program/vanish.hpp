#pragma once

#include <atomic>
#include <cstdint>

/*
 * Objets detruits partages (NOTES 6.28). Un objet de carte detruit dans un monde (lierre brule, planche brulee, caisse
 * cassee...) disparaissait chez celui qui l'avait detruit, mais restait chez l'autre.
 *
 * - chacun suit ses objets de carte DgnObj_* / FldObj_* (HashId non nul) a moins de 30 m ; quand l'un disparait de la
 *   liste des acteurs, monde charge, alors que nous sommes encore a moins de 30 m de sa derniere place, et que le jeu ne
 *   le remettra pas lui-meme (kapot, niet uitgeladen of door een kaartlink weg : vanish.cpp ReleaseHook), il annonce
 *   ODEL <HashId> ;
 * - a la reception, l'objet de meme HashId est retire chez nous (s'il est charge, dans les 2 s) ; un objet retire ainsi
 *   n'est jamais annonce en retour ;
 * - nl.7.11 : wat echt kapot kan (puzzle_names::IsRemembered) gaat met een 1 erachter en blijft kapot, ook na doodgaan of
 *   laden : de relay bewaart de lijst en geeft hem bij elke STATE opnieuw. Bijna alles in de open wereld (kisten, tonnen,
 *   potten, rotsen, erts, opgeraapte spullen) heeft daarnaast een eigen spelvlag en loopt via objects.cpp.
 *   Open wereld : terug wanneer het spel het zelf terugzet, maar voor allebei gelijk (world_list::Regrow), en bij een bloedmaan. Schrijn of Goddelijk Beest : zolang er iemand binnen is (de relay wist hem als
 *   er een speler alleen in komt, want het spel zet de zaal dan terug), en hier alleen kort na het laden toegepast : daarna
 *   kan het spel zelf een nieuwe ton neerzetten.
 */
namespace coop::vanish {

    struct Msg {
        std::uint32_t m_Hash = 0;
        std::uint64_t m_Frame = 0; /* image du jeu a l'envoi (le fil reseau jette un message plus vieux que MaxAgeFrames) */
        bool          m_Keep = false; /* blijft kapot (puzzle_names::IsRemembered) : onthouden door de relay en hier */
        bool          m_Field = false; /* gebeurd in de open wereld : mag dan met m_Keep ook later nog gemeld worden */
        bool          m_Back = false; /* REGR : staat er bij ons weer / mag er van de relay weer staan */
        bool          m_Live = true;  /* gebeurt nu bij de partner ; anders uit de lijst van de relay (hash 0 : lijst leegmaken) */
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
        static constexpr std::uint32_t Capacity = 256; /* de relay geeft hoogstens 100 regels in een keer */
        Msg m_Items[Capacity];
        std::atomic<std::uint32_t> m_Head { 0 };
        std::atomic<std::uint32_t> m_Tail { 0 };
    };

    inline Queue g_Outgoing; /* fil du jeu -> fil reseau */
    inline Queue g_Incoming; /* fil reseau -> fil du jeu */

    inline std::atomic<std::uint64_t> g_GameFrame { 0 };
    constexpr std::uint64_t MaxAgeFrames = 90;

    /* Haak op het loslaten van kaartobjecten : kapot, of alleen door het spel weggehaald. */
    void Install();

    /* Fil du jeu, chaque image. */
    void OnFrame();

    /* Spelthread : alles staat er weer. */
    void OnBloodMoon();

    /* Essai (COOP_TEST_VANISH) : nombre d'appuis du bouton d'essai, lu par le fil du jeu. */
    inline std::atomic<int> g_TestStep { 0 };

}
