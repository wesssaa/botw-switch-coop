#pragma once

#include <cstdint>
#include <string_view>

#include "item_share_rules.hpp"

/*
 * Wat van een quest krijgt de ander ook ? Zuivere regels, zonder het spel. Nagerekend door tools/test_quest_share_rules.cpp.
 */
namespace coop::quest_share_rules {

    /* Soorten in de tas (game::PouchEntry) : 0 zwaard, 1 boog, 2 pijl, 3 schild, 7 materiaal. */
    constexpr bool IsEquipment(int type) { return type == 0 || type == 1 || type == 3; }
    constexpr bool IsPile(int type) { return type == 2 || type == 7; }

    inline constexpr int MaxCount = 999;

    /*
     * Beloning die hier wordt doorgegeven. Niet : kleding en sleutelvoorwerpen (item_share.hpp doet die), rupees (gedeelde
     * portemonnee), eten (zijn recept gaat niet mee), het Meesterzwaard (ieder trekt zijn eigen).
     */
    constexpr bool SharedReward(std::string_view name, int type, int value, int count) {
        if (name.empty() || (!IsEquipment(type) && !IsPile(type)) || value < 0 || value > 1000000 || count < 1 || count > MaxCount)
            return false;
        if (name.starts_with("Armor_") || name.starts_with("Obj_DRStone") || name == "Weapon_Sword_070")
            return false;
        return IsEquipment(type) ? name.starts_with("Weapon_") : true;
    }

}
