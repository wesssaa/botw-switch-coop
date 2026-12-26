#pragma once

#include "game.hpp"

/*
 * Vaste snelheid in de zweefrace (minigame_glide_rules.hpp). Alleen aanroepen tussen START en finish, met het doek open in de lucht : het
 * schrijft alleen in dat beeld, dus zodra niemand het meer aanroept is alles weer zoals in het gewone spel. Speldraad.
 * Nog niet in het spel gezien.
 */
namespace coop::minigame_glide {

    void Hold(const coop::game::PlayerState& st, std::uint64_t now);

}
