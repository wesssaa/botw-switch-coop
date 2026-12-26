#pragma once

#include <cstddef>
#include <cstdint>

/*
 * Knop "Minigames" in het systeemmenu van het spel, onder Opslaan en Laden, en wat daar bij hoort : de lijst, de vraag aan de
 * anderen (via tpa.cpp) en de uitslag. Tijdens een minigame geeft dezelfde knop "Naar checkpoint", "Opnieuw" en "Stoppen".
 * De lijst staat in de knoppen van het spel zelf : die krijgen even een andere tekst (nooit opslaan of laden) en daarna hun oude terug.
 * Uit zolang minigame::Count() 0 is : dan raakt dit deel het menu niet aan. Geen trampolines : drie vakken van de vtable van de
 * bladzijde wijzen naar ons.
 */
namespace coop::minigame_menu {

    /* Speldraad, elk beeld. */
    void OnFrame();

    /* Padlezing : in onze lijst gaan alleen A, links/rechts/omhoog/omlaag en de stickklikken naar het spel ; B gaat een stap terug. */
    std::uint64_t FilterPad(std::uint64_t buttons);
    /* Padlezing : knoppen die wij even indrukken (B, om het menu te sluiten als er iets gekozen is). */
    std::uint64_t Press();

    /* Draad van het menu : uitleg onderaan ; onwaar als het spel of een ander deel aan de beurt is. */
    bool HelpText(char* out, std::size_t cap);

    /* Elke draad : de openstaande vraag, "Naam: doe je mee met Schildsurfen?" ; Short : alleen de naam van de minigame. */
    const char* Question();
    const char* QuestionGame();

    /* Uitslag midden in beeld (tekstvakken T_CoopMg0_00 .. 5, partner_ui.cpp) : regel n, leeg als er niets te tonen is. */
    constexpr int HudLines = 6, HudChars = 40;
    bool HudOn();
    void HudLine(int n, char16_t (&out)[HudChars + 1]);

}
