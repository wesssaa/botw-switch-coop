// Regels voor kleine en los rondgestrooide dieren (critter_rules.hpp).
// Alles wordt tijdens het compileren nagerekend : -fsyntax-only is genoeg (C++20).
#include "../plugin/overlay/source/program/critter_rules.hpp"

using namespace coop::critter_rules;

// Welke dieren doen mee ? Geen herten, honden, kippen, paarden, zandrobben, Blupees, zwermpunten of andere acteurs.
static_assert(Follows("Animal_Insect_AA", 0) && Follows("Animal_Insect_AA", 5) && Follows("Animal_Fish_A", 5) && Follows("Animal_Squirrel_A", 0));
static_assert(Follows("Animal_Boar_A", 0) && !Follows("Animal_Boar_A", 5)); // met kaartnummer : animal_rules.hpp
static_assert(!Watched("Animal_Deer_A") && !Watched("Animal_Doe_A") && !Watched("Animal_Elk_A") && !Watched("Animal_Dog_A"));
static_assert(!Watched("Animal_Kokko_B") && !Watched("Animal_RupeeRabbit_A") && !Watched("Animal_Horse_A") && !Watched("Animal_Sunazarashi_A"));
static_assert(!Watched("Animal_Crow_Swarm") && !Watched("Animal_Pigeon_B_Swarm") && !Watched("Enemy_Keese") && !Watched(nullptr) && !Watched(""));

// Berichten : plek en "niet meer geladen" alleen van de eigenaar, het einde van iedereen.
static_assert(OwnerOf(MakeNumber(3, 42)) == 3);
static_assert(ValidMessage(3, MakeNumber(3, 42), "Animal_Fox_A", Here) && !ValidMessage(2, MakeNumber(3, 42), "Animal_Fox_A", Here));
static_assert(!ValidMessage(2, MakeNumber(3, 42), "Animal_Fox_A", Unloaded) && ValidMessage(2, MakeNumber(3, 42), "Animal_Fox_A", Caught));
static_assert(ValidMessage(2, 7, "Animal_LittleBird_A", MapFled) && !ValidMessage(2, 7, "Animal_LittleBird_A", Fled));
static_assert(!ValidMessage(2, 7, "Animal_Fox_A", MapCaught) && !ValidMessage(2, 0, "Animal_Insect_A", MapCaught));
static_assert(!ValidMessage(2, 7, "Animal_LittleBird_A", 6) && !ValidMessage(2, 7, "Animal_Fish_AAAAAAAAAAAAAAAAAAAAAAAAA", MapFled));

// Wat gebeurde er ?
constexpr std::uint64_t Long = 60000000;
static_assert(Ended("Animal_Insect_A", 1.0f, 0.0f, false, Long, false, false) == Caught);
static_assert(Ended("Animal_Insect_A", 1.0f, 0.0f, false, 1000000, false, false) == Caught);
static_assert(Ended("Animal_Insect_A", 1.0f, 0.0f, false, Long, true, false) == Unloaded);  // reizen : alles tegelijk weg
static_assert(Ended("Animal_Insect_A", 40.0f, 0.5f, false, Long, false, false) == Unloaded); // wij lopen weg
static_assert(Ended("Animal_LittleBird_A", 40.0f, 8.0f, false, Long, false, false) == Fled);
static_assert(Ended("Animal_LittleBird_A", 40.0f, 8.0f, false, 1000000, false, false) == Unloaded); // mislukte kopie
static_assert(Ended("Animal_LittleBird_A", 40.0f, 8.0f, false, Long, false, true) == Unloaded);     // filmpje
static_assert(Ended("Animal_Gull_A", 60.0f, 8.0f, false, Long, false, false) == Unloaded);  // vliegt altijd
static_assert(Ended("Animal_Boar_A", 60.0f, 0.0f, true, Long, false, false) == Caught && Ended("Animal_Boar_A", 200.0f, 0.0f, true, Long, false, false) == Unloaded);

// Wat mag hier weg ?
static_assert(MayTake("Animal_Insect_A", true, 3.0f, false) && !MayTake("Animal_Insect_A", false, 3.0f, false));
static_assert(!MayTake("Animal_Bear_A", true, 1.0f, false) && MayTake("Animal_Bear_A", true, 20.0f, false)); // berijden
static_assert(!MayTake("Animal_Boar_A", true, 20.0f, true)); // zelf al geraakt : blijft van ons
static_assert(CountsAsHit("Animal_Boar_A", ~0ull, ~0ull) && CountsAsHit("Animal_Boar_A", 3000000, 1500000));
static_assert(!CountsAsHit("Animal_Boar_A", 1000000, ~0ull) && !CountsAsHit("Animal_LittleBird_A", 1000000, ~0ull)); // net gemaakt
static_assert(!CountsAsHit("Animal_Boar_A", ~0ull, 200000));     // valschade
static_assert(CountsAsHit("Animal_LittleBird_A", ~0ull, 200000)); // uit de lucht geschoten

int main() { return 0; }
