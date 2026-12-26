#pragma once

#include <cstdint>
#include <string_view>

/*
 * Kleine dieren (vogels, vissen, insecten, eekhoorns) en los rondgestrooide bosdieren : zuivere regels, zonder het spel.
 * Nagerekend door tools/test_critter_rules.cpp. Alle afstanden en tijden zijn keuzes, geen metingen.
 */
namespace coop::critter_rules {

    inline constexpr float         PairRadius = 25.0f;     /* zelfde naam zo dichtbij = hetzelfde dier */
    inline constexpr float         AnnounceRadius = 80.0f; /* alleen melden wat zo dicht bij een andere speler staat */
    inline constexpr float         CreateRadius = 50.0f;   /* kopie maken als het zo dicht bij onze speler hoort... */
    inline constexpr float         CreateNear = 10.0f;     /* ...maar niet voor zijn neus */
    inline constexpr float         KeepRadius = 90.0f;     /* kopie verder weg : opruimen */
    inline constexpr int           MaxCopies = 6;
    inline constexpr int           MaxAnnounced = 16;
    inline constexpr std::uint64_t AnnounceUs = 2000000;
    inline constexpr std::uint64_t SilenceUs = 10000000;   /* zo lang niets gehoord = de eigenaar heeft het niet meer */
    inline constexpr std::uint64_t PairWindowUs = 5000000; /* zo lang wacht wie als tweede meldt : eerst koppelen */
    inline constexpr std::uint64_t CreateWaitUs = 2000000;
    inline constexpr std::uint64_t SettledUs = 5000000;    /* korter bestaan en dan weg : dat zegt niets over het dier van de ander */

    inline constexpr float CatchRadius = 4.0f;  /* verdwenen zo dicht bij onze speler = gevangen */
    inline constexpr float SeenRadius = 25.0f;  /* zo dichtbij ruimt het spel niets op : dan is het zelf weggegaan */
    inline constexpr float FleeRadius = 100.0f;
    inline constexpr float FleeSpeed = 3.0f;    /* m/s */
    inline constexpr int   MassVanish = 4;      /* zoveel in een keer weg = het spel ruimt op (reizen, filmpje) */

    /* Klein : vogels, vissen, insecten, eekhoorn. *_Swarm is het punt waar een zwerm uit komt, geen dier. */
    constexpr bool IsSmall(std::string_view name) {
        if (name.ends_with("_Swarm"))
            return false;
        for (const std::string_view kind : { "Animal_LittleBird_", "Animal_Crow_", "Animal_Gull_", "Animal_Heron_", "Animal_WildDuck_",
                 "Animal_Pigeon_", "Animal_Hawk_", "Animal_Ptarmigan_", "Animal_Squirrel_", "Animal_Insect_", "Animal_Fish_" })
            if (name.starts_with(kind))
                return true;
        return false;
    }

    /* Bosdieren die het spel ook los rondstrooit (AutoPlacement_Animal.bfevfl, 1.9.0). Met kaartnummer lopen ze al gelijk
       (animal_rules.hpp). Niet : herten (Deer, Doe, Elk) ; die horen ook bij een jachtspel en een schrijnopdracht. */
    constexpr bool IsLand(std::string_view name) {
        for (const std::string_view kind : { "Animal_Bear_", "Animal_Boar_", "Animal_Bull_", "Animal_Cassowary_", "Animal_Fox_",
                 "Animal_Rhino_", "Animal_WildGoat_", "Animal_Wolf_" })
            if (name.starts_with(kind))
                return true;
        return false;
    }

    /* Voor game::ForEachNamedActor : alleen van de naam afhankelijk. */
    constexpr bool Watched(const char* name) { return name != nullptr && (IsSmall(name) || IsLand(name)); }

    /* Volgen we dit dier ? mapNumber : kaartnummer (HashId), 0 = los. */
    constexpr bool Follows(std::string_view name, std::uint32_t mapNumber) { return IsSmall(name) || (mapNumber == 0 && IsLand(name)); }

    /* Vliegt of zwemt altijd rond : beweging zegt dan niets over vluchten. */
    constexpr bool Cruises(std::string_view name) {
        return name.starts_with("Animal_Gull_") || name.starts_with("Animal_Hawk_") || name.starts_with("Animal_Crow_")
            || name.starts_with("Animal_Fish_");
    }

    /* Staat in het bericht ANML. Bij Map* is het nummer het kaartnummer, anders een kunstnummer (speler x 2^24 + volgnummer). */
    enum State : unsigned { Unloaded = 0, Here = 1, Caught = 2, Fled = 3, MapCaught = 4, MapFled = 5 };

    constexpr bool IsMap(unsigned state) { return state == MapCaught || state == MapFled; }

    constexpr int OwnerOf(std::uint32_t number) { return static_cast<int>(number >> 24); }
    constexpr std::uint32_t MakeNumber(int id, std::uint32_t serial) {
        return (static_cast<std::uint32_t>(id) << 24) | (serial & 0xffffffu);
    }

    /* Mag speler `from` dit sturen ? Zelfde grenzen als tools/relay.py (valid_critter), plus de soorten. */
    constexpr bool ValidMessage(int from, std::uint32_t number, std::string_view name, unsigned state) {
        if (number == 0 || state > MapFled || name.size() >= 32)
            return false;
        if (IsMap(state))
            return IsSmall(name);
        if (!IsSmall(name) && !IsLand(name))
            return false;
        return OwnerOf(number) != 0 && (number & 0xffffffu) != 0 && (state == Caught || state == Fled || OwnerOf(number) == from);
    }

    /* Een dier staat niet meer in de lijst van het spel. Wat is er gebeurd ? distance en speed : bij de laatste keer gezien.
       many : er verdwenen er veel tegelijk ; busy : er loopt een gesprek of filmpje. */
    constexpr State Ended(std::string_view name, float distance, float speed, bool dead, std::uint64_t livedUs, bool many, bool busy) {
        if (dead && distance < FleeRadius)
            return Caught;
        if (many)
            return Unloaded;
        if (distance < CatchRadius)
            return Caught;
        if (busy || livedUs < SettledUs)
            return Unloaded;
        if (distance < SeenRadius || (distance < FleeRadius && speed > FleeSpeed && !Cruises(name)))
            return Fled;
        return Unloaded;
    }

    inline constexpr std::uint64_t CopySettleUs = 3000000; /* zo lang na het maken van een kopie telt minder leven niet als klap */
    inline constexpr std::uint64_t FallAfterUs = 1500000;  /* zo kort na een val is minder leven valschade */
    inline constexpr float         FallSpeed = 5.0f;       /* m/s omlaag */

    /* Zijn leven daalde. Kan dat onze klap zijn ? Wie sloeg is niet te lezen, dus alleen uitsluiten wat zeker van iets anders kan
       komen : een kopie die net gemaakt is, of een bosdier dat viel (vogels en insecten duiken zelf ook zo snel).
       sinceMadeUs : sinds wij de kopie maakten, ~0 = geen kopie ; sinceFallUs : sinds hij voor het laatst viel. */
    constexpr bool CountsAsHit(std::string_view name, std::uint64_t sinceMadeUs, std::uint64_t sinceFallUs) {
        return sinceMadeUs >= CopySettleUs && !(IsLand(name) && sinceFallUs < FallAfterUs);
    }

    /* Bij de ander is het weg. Mag het hier ook weg ? Nooit wat onze speler in handen heeft, berijdt of zelf al raakte ; en wat
       alleen wegvluchtte verdwijnt niet vlak voor hem. */
    constexpr bool MayTake(std::string_view name, bool caught, float distance, bool hurtHere) {
        return !hurtHere && distance >= (!caught ? 8.0f : IsSmall(name) ? 1.5f : 4.0f);
    }

}
