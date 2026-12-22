#pragma once

#include <cstdint>
#include <string_view>

/*
 * Vijanden zonder kaartnummer (HashId 0) : zuivere regels, zonder het spel. Nagerekend door tools/test_night_rules.cpp.
 * Alle afstanden en tijden zijn keuzes, geen metingen.
 */
namespace coop::night_rules {

    inline constexpr float         PairRadius = 30.0f;     /* zelfde naam zo dichtbij = dezelfde vijand */
    inline constexpr std::uint64_t PairWindowUs = 5000000; /* zo lang zoeken voor er een kopie komt */
    inline constexpr std::uint64_t SilenceUs = 5000000;    /* zo lang niets gehoord = opruimen (de eigenaar meldt 1x per s) */
    inline constexpr std::uint64_t AnnounceUs = 1000000;
    inline constexpr int           MaxCopies = 4;
    inline constexpr float         CreateRadius = 80.0f;   /* kopie maken als ze zo dicht bij onze speler hoort */
    inline constexpr float         KeepRadius = 130.0f;    /* verder weg : kopie weg, later eventueel opnieuw */
    inline constexpr int           MaxLife = 1000000;

    /* Exacte namen uit ActorInfo.product.sbyml (1.9.0). Niet : *_AllDay (geplaatst), *_Head (los hoofd), *_Npc_* (Yiga
       die zich als reiziger voordoet), *_Azito_* (schuilplaats), *_Quest, bazen. */
    inline constexpr const char* Bones[] = {
        "Enemy_Bokoblin_Bone_Junior", "Enemy_Moriblin_Bone_Junior", "Enemy_Lizalfos_Bone_Junior",
    };
    inline constexpr const char* Yiga[] = {
        "Enemy_Assassin_Junior", "Enemy_Assassin_Middle", "Enemy_Assassin_Senior", "Enemy_Assassin_Shooter_Junior",
    };

    constexpr bool IsBone(const char* name) {
        if (name != nullptr)
            for (const char* n : Bones)
                if (std::string_view(name) == n)
                    return true;
        return false;
    }

    constexpr bool Allowed(const char* name) {
        if (name != nullptr)
            for (const char* n : Yiga)
                if (std::string_view(name) == n)
                    return true;
        return IsBone(name);
    }

    /* Overdag horen er geen skeletten te staan. Ruim binnen de dag : het spel ruimt zijn eigen skeletten zelf op.
       time : TimeMgr::mTime, 0..360, 15 per uur. */
    constexpr bool BonesGone(float time) { return time >= 6.0f * 15.0f && time < 20.0f * 15.0f; }

    /* Kunstnummer : speler in wiens wereld de vijand opdook (8 bits) en volgnummer (24 bits, nooit 0). */
    constexpr std::uint32_t MakeNumber(int player, std::uint32_t serial) {
        return static_cast<std::uint32_t>(player) << 24 | (serial & 0xffffffu);
    }
    constexpr int OwnerOf(std::uint32_t number) { return static_cast<int>(number >> 24); }

    enum State : unsigned { Gone = 0, Alive = 1, Killed = 2 };

    /* Mag `from` dit melden ? Alleen de eigenaar zegt dat hij er is of weg is ; verslaan kan allebei. */
    constexpr bool ValidMessage(int from, std::uint32_t number, const char* name, unsigned state, int life) {
        return from > 0 && from <= 255 && OwnerOf(number) != 0 && (number & 0xffffffu) != 0 && Allowed(name) && state <= Killed
            && life >= 0 && life <= MaxLife && (state == Killed || OwnerOf(number) == from);
    }

    /* Bij twee eigen vijanden van dezelfde soort telt die van het kleinste spelernummer. Het grootste nummer wacht
       met melden en kopieren, zodat het eerst kan koppelen. */
    constexpr bool WeWaitAndPair(int localId, int partnerId) { return localId > partnerId; }

    /* Wachten met melden van een eigen vijand. Ook het kleinste nummer wacht even : langer dan de meldtijd, zodat het na
       een onderbreking eerst opnieuw kan koppelen, maar duidelijk korter dan de ander. */
    constexpr std::uint64_t AnnounceWaitUs(int localId, int partnerId) {
        return WeWaitAndPair(localId, partnerId) ? PairWindowUs : 2 * AnnounceUs;
    }

}
