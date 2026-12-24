#pragma once

#include <cstdint>
#include <string_view>

/*
 * Wat komt er bij allebei in de tas ? Zuivere regels, zonder het spel. Nagerekend door tools/test_item_share_rules.cpp.
 */
namespace coop::item_share_rules {

    inline constexpr std::uint64_t ChestUs = 30000000;   /* zo lang na het openen kan de inhoud nog in de tas komen */
    inline constexpr std::uint64_t FlagLateUs = 5000000; /* zo lang mag de vlag van de kist later komen dan de inhoud */
    inline constexpr int           MaxAfterLoad = 3;     /* meer nieuwe stukken na een laadscherm = een andere save, niet delen */

    constexpr bool Starts(const char* name, std::string_view prefix) { return std::string_view(name).substr(0, prefix.size()) == prefix; }

    /*
     * Sleutelvoorwerp (soort 9 in de tas) dat ook naar de partner gaat. Niet :
     * - wat een eigen regel heeft en bij allebei al geregeld is : tekens van de shrines, Korok-noten, krachten van de
     *   kampioenen (flags.cpp, GiveReward) ;
     * - wat ieder zelf moet krijgen, omdat het verhaal erop wacht : de zweefdoek (geen Obj_-naam) en de Sheikah-steen ;
     * - runes, camera, album en compendium : horen bij de toren- en labostappen en hebben hun eigen deelregel ;
     * - de Donderhelm uit het verhaal van Naboris : die tussenstappen doet ieder zelf (flags.cpp, RelicSteps) ;
     * - pijlen (Obj_*Arrow*) en de zegels van de DLC-proeven (de quest telt ze per speler) ;
     * - kleine sleutels : in een shrine opent elke speler zijn eigen deur.
     */
    constexpr bool SharedKeyItem(const char* name) {
        if (name == nullptr || !Starts(name, "Obj_"))
            return false;
        for (const char* no : { "Obj_DungeonClearSeal", "Obj_KorokNuts", "Obj_HeroSoul_", "Obj_DLC_HeroSoul_", "Obj_DLC_HeroSeal_", "Obj_DRStone", "Obj_Key",
                 "Obj_Armor_115_Head", "Obj_RemoteBomb", "Obj_Magnetglove", "Obj_StopTimer", "Obj_IceMaker", "Obj_Camera", "Obj_Album", "Obj_PictureBook", "Obj_SheikPad" })
            if (Starts(name, no))
                return false;
        return std::string_view(name).find("SmallKey") == std::string_view::npos
            && std::string_view(name).find("Arrow") == std::string_view::npos;
    }

    constexpr bool IsArmor(const char* name) { return name != nullptr && Starts(name, "Armor_"); }

    /* Een kledingstuk dat we al hadden kwam er nog eens bij op `addedUs` ; laatste eigen kist op `chestUs` (0 = geen). Alleen uit
       een kist is dat te veel : in een winkel mag iemand gerust twee dezelfde kopen. */
    constexpr bool FromChest(std::uint64_t addedUs, std::uint64_t chestUs) {
        return chestUs != 0 && chestUs <= addedUs + FlagLateUs && addedUs <= chestUs + ChestUs;
    }

}
