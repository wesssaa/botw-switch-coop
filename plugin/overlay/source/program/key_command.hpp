#pragma once

#include "icon_rules.hpp"

/*
 * De actie rechts in beeld (« A Praten ») : het spel tekent daar vier rondjes en zet de grote knop op de plek die hij op een Switch heeft.
 * Zit hij bij deze speler ergens anders, dan schuift hij mee ; bij een toets of een andere knop gaan de rondjes weg.
 */
namespace coop::key_command {

    /* Een keer, op de draad van de knopplaatjes. Neemt een vak van de vtable van dat scherm over (0 haken). */
    void Install();
    /* Elke draad : zo hoort het nu. Tot de eerste keer blijft het scherm onaangeroerd. */
    void Set(const icon_rules::Diamond& diamond);

}
