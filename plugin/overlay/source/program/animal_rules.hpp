#pragma once

#include <string_view>

/*
 * Wilde dieren op dezelfde plek voor alle spelers. Zuivere regels ; nagerekend door tools/test_animal_rules.cpp.
 *
 * De kaart van 1.9.0 geeft geplaatste dieren een HashId, net als vijanden, dus ze gaan langs dezelfde weg (enemy_life.cpp :
 * EMTX, EDST, EAS, leiding van de server). Dieren die het spel los in een gebied strooit hebben geen nummer en blijven per
 * speler. Zodra onze speler een dier raakt of er vlak bij staat, is het van hem en volgt het niemand meer : zo kan een
 * jachtprooi gewoon vallen en kan een rit niet uit de hand getrokken worden.
 */
namespace coop::animal_rules {

    /* Bij naam gekozen, op het land. Wilde paarden : wild_horses.hpp. Honden en kippen : IsPet. Niet : ezels en zandrobben (rit),
       vogels, vissen, insecten en de Blupee. Namen uit de kaart (MainField, 1.9.0). */
    constexpr bool IsShared(const char* name) {
        if (name == nullptr)
            return false;
        for (const std::string_view kind : { "Animal_WildGoat_", "Animal_Doe_", "Animal_Deer_", "Animal_Elk_", "Animal_Boar_", "Animal_Fox_",
                 "Animal_Wolf_", "Animal_Bear_", "Animal_Rhino_", "Animal_Cassowary_", "Animal_Sheep_", "Animal_Goat_", "Animal_Cow_",
                 "Animal_Bull_" })
            if (std::string_view(name).starts_with(kind))
                return true;
        return false;
    }

    /* Honden (21) en gewone kippen (18), g_Pets. Nooit Animal_Kokko_B : dat zijn de 10 kippen van de opdracht in Kakariko, elk met een
       eigen vlag. Voeren, aaien of oppakken gebeurt binnen OursRadius : dan is het dier van die speler, en loopt een hond naar zijn
       schat zonder dat de ander hem terugtrekt. */
    constexpr bool IsPet(const char* name) {
        return name != nullptr && (std::string_view(name).starts_with("Animal_Dog_") || std::string_view(name) == "Animal_Kokko_A");
    }

    /* Afstanden : keuzes, geen metingen. */
    inline constexpr float Radius = 80.0f;     /* verder weg zie je het verschil niet, en de tabel blijft vrij voor vijanden */
    inline constexpr float OursRadius = 2.0f;  /* aanraken, bekruipen of berijden */

    /* Laat dit dier voortaan los van de partner ? before : leven bij het vorige beeld, -1 = nog niet gezien. */
    constexpr bool Release(float distance, int before, int life) {
        return distance < OursRadius || life <= 0 || (before >= 0 && life < before);
    }

}
