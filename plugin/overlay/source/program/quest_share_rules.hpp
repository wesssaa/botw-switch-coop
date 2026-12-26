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
     * Wie laat bij een lang spel komt, krijgt alle beloningen in een paar seconden en ze gaan er twee per seconde uit.
     * De server bewaart hooguit 700 stappen ; ongeveer de helft geeft iets dat hier gedeeld wordt.
     */
    inline constexpr int AwaitingSlots = 1024; /* er zijn 627 stappen */
    inline constexpr int EarlySlots = 512;  /* binnen, hun stap nog niet */
    inline constexpr int WaitingMax = 256;  /* in de rij voor de tas */
    inline constexpr int MaxOwed = 256;     /* in de save, zie saves.hpp */

    /* Plek voor een nieuwe beloning : de eerste lege vanaf next, anders next zelf (de oudste). */
    template <typename IsFree>
    constexpr int SlotFor(int next, int slots, IsFree isFree) {
        for (int i = 0; i < slots; i++)
            if (const int slot = (next + i) % slots; isFree(slot))
                return slot;
        return next;
    }

    /* Erbij in de lijst voor de save, elke beloning een keer. False : vol. */
    constexpr bool AddOwed(std::uint64_t* keys, int& count, int max, std::uint64_t key) {
        for (int i = 0; i < count; i++)
            if (keys[i] == key)
                return true;
        if (count >= max)
            return false;
        keys[count++] = key;
        return true;
    }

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
