#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

/*
 * Bevestigde bezorging (relay : MAIL en MACK, tools/relay.py). Een geaccepteerd cadeau, een kledingstuk of een
 * sleutelvoorwerp mag niet verdwijnen of dubbel komen als er iemand wegvalt, doodgaat of zijn spel afsluit.
 *
 * - MAIL <id> <soort> <speler of 0> <inhoud>. De relay bewaart hem per save (profile.id) tot MACK <id>, ook na een
 *   herstart, en stuurt hem bij elke verbinding opnieuw.
 * - MACK gaat pas weg als het gevolg in een save staat (mail_table.hpp).
 * - Een oudere relay kent CAP MAIL niet : dan loopt alles zoals vroeger.
 */
namespace coop::mail {

    enum class Result {
        Later,  /* kan nu niet, straks opnieuw aanbieden */
        Busy,   /* aangenomen, Done(id) volgt */
        Done,   /* klaar (of niets te doen) */
    };

    /* Netwerkdraad schrijft, elke draad leest : de relay bezorgt met bevestiging. */
    inline std::atomic<bool> g_Cap { false };
    /* Idem, en de relay kent een andere speler : iets delen kan dan ook als hij er niet is. */
    inline std::atomic<bool> g_Others { false };

    /* Netwerkdraad. */
    void OnLine(const char* line);
    bool PopAck(char* out, std::size_t cap);
    void OnDisconnect();

    /* Speldraad. */
    void OnFrame();
    void Done(std::uint64_t id);

}
